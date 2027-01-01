#pragma once
#include <algorithm>
#include <array>
#include <chrono>
#include <stdexcept>
#include <string>
#include <string_view>
#ifdef _WIN32
#include <windows.h>
#endif

namespace relay::serial {
// Accept a port number only. Never pass a user-supplied path, device
// namespace, UNC name, or alternate data stream through to CreateFile.
inline int portNumber(std::string_view name) {
    if (name.size() < 4 || name.size() > 6 || name[3] == '0' || (name[0] != 'C' && name[0] != 'c') ||
        (name[1] != 'O' && name[1] != 'o') || (name[2] != 'M' && name[2] != 'm'))
        return 0;
    int port = 0;
    for (char digit : name.substr(3)) {
        if (digit < '0' || digit > '9')
            return 0;
        port = port * 10 + (digit - '0');
    }
    return port <= 256 ? port : 0;
}
inline bool validBaud(int baud) {
    return baud >= 50 && baud <= 4000000;
}

#ifdef _WIN32
class Port {
    HANDLE handle = INVALID_HANDLE_VALUE;
    DCB previous{};
    COMMTIMEOUTS timeouts{};
    bool configured = false;

  public:
    Port() = default;
    Port(const Port &) = delete;
    Port &operator=(const Port &) = delete;
    ~Port() {
        if (handle == INVALID_HANDLE_VALUE)
            return;
        if (configured) {
            SetCommTimeouts(handle, &timeouts);
            SetCommState(handle, &previous);
        }
        CloseHandle(handle);
    }
    HANDLE open(int number, int baud) {
        if (number < 1 || number > 256 || !validBaud(baud) || handle != INVALID_HANDLE_VALUE)
            throw std::runtime_error("Invalid serial port or baud rate.");
        auto path = L"\\\\.\\COM" + std::to_wstring(number);
        handle = CreateFileW(path.c_str(), GENERIC_READ | GENERIC_WRITE, 0, nullptr, OPEN_EXISTING,
                             FILE_FLAG_OVERLAPPED, nullptr);
        if (handle == INVALID_HANDLE_VALUE)
            throw std::runtime_error(
                "Cannot open the serial port. Check the COM number and whether it is in use.");
        previous.DCBlength = sizeof previous;
        if (!GetCommState(handle, &previous) || !GetCommTimeouts(handle, &timeouts))
            throw std::runtime_error("Cannot read the serial port settings.");
        auto dcb = previous;
        dcb.BaudRate = DWORD(baud);
        dcb.ByteSize = 8;
        dcb.Parity = NOPARITY;
        dcb.StopBits = ONESTOPBIT;
        dcb.fBinary = TRUE;
        dcb.fParity = FALSE;
        dcb.fOutxCtsFlow = FALSE;
        dcb.fOutxDsrFlow = FALSE;
        dcb.fDtrControl = DTR_CONTROL_ENABLE;
        dcb.fDsrSensitivity = FALSE;
        dcb.fTXContinueOnXoff = TRUE;
        dcb.fOutX = FALSE;
        dcb.fInX = FALSE;
        dcb.fErrorChar = FALSE;
        dcb.fNull = FALSE;
        dcb.fRtsControl = RTS_CONTROL_ENABLE;
        dcb.fAbortOnError = FALSE;
        // Return any available bytes immediately, or wait for the first.
        COMMTIMEOUTS limits{MAXDWORD, MAXDWORD, 1000, 0, 5000};
        configured = true;
        if (!SetCommState(handle, &dcb) || !SetCommTimeouts(handle, &limits))
            throw std::runtime_error(
                "Cannot set the serial speed or 8N1. Check the port driver and baud rate.");
        return handle;
    }
};

// One read and one write can remain outstanding independently. Always
// reap cancellation before releasing the buffers or closing the device.
class Operation {
    HANDLE port;
    OVERLAPPED op{};
    bool active = false;

  public:
    explicit Operation(HANDLE h) : port(h) {
        op.hEvent = CreateEventW(nullptr, TRUE, FALSE, nullptr);
        if (!op.hEvent)
            throw std::runtime_error("Cannot create the serial event.");
    }
    Operation(const Operation &) = delete;
    Operation &operator=(const Operation &) = delete;
    ~Operation() {
        if (active) {
            CancelIoEx(port, &op);
            DWORD n = 0;
            GetOverlappedResult(port, &op, &n, TRUE);
        }
        CloseHandle(op.hEvent);
    }
    HANDLE event() const { return op.hEvent; }
    bool pending() const { return active; }
    int step(bool write, char *bytes, DWORD count) {
        DWORD n = 0;
        if (!active) {
            ResetEvent(op.hEvent);
            if (write ? WriteFile(port, bytes, count, &n, &op) : ReadFile(port, bytes, count, &n, &op))
                return int(n);
            if (GetLastError() == ERROR_IO_PENDING) {
                active = true;
                return -1;
            }
        } else {
            if (GetOverlappedResult(port, &op, &n, FALSE)) {
                active = false;
                return int(n);
            }
            if (GetLastError() == ERROR_IO_INCOMPLETE)
                return -1;
            active = false;
        }
        throw std::runtime_error(write ? "Serial write failed." : "Serial read failed.");
    }
};

template <class Check, class Next, class Data, class Idle>
void transfer(HANDLE port, HANDLE wake, int baud, Check check, Next next, Data data, Idle idle) {
    using Clock = std::chrono::steady_clock;
    std::array<char, 32768> input;
    struct Buffer {
        std::string bytes;
        ~Buffer() { SecureZeroMemory(bytes.data(), bytes.size()); }
    } output;
    auto &pending = output.bytes;
    size_t offset = 0;
    Operation read(port), write(port);
    HANDLE events[]{wake, read.event(), write.event()};
    auto progress = Clock::now();
    for (;;) {
        check();
        bool busy = false;
        int n = read.step(false, input.data(), DWORD(input.size()));
        if (n > 0) {
            data(std::string_view(input.data(), size_t(n)));
            busy = true;
        }
        if (pending.empty()) {
            next(pending);
            progress = Clock::now();
        }
        if (!pending.empty()) {
            // At most about one second of wire time even at low rates.
            DWORD count = DWORD(std::min<size_t>(std::min(baud / 10, 32768), pending.size() - offset));
            n = write.step(true, pending.data() + offset, count);
            if (n > 0) {
                SecureZeroMemory(pending.data() + offset, size_t(n));
                offset += size_t(n);
                if (offset == pending.size()) {
                    pending.clear();
                    offset = 0;
                }
                progress = Clock::now();
                busy = true;
            } else if (!n || Clock::now() - progress > std::chrono::seconds(6))
                throw std::runtime_error("Serial write timed out.");
        }
        idle();
        if (!busy && read.pending() &&
            WaitForMultipleObjects(write.pending() ? 3 : 2, events, FALSE, 10) == WAIT_FAILED)
            throw std::runtime_error("Serial wait failed.");
    }
}
#endif
} // namespace relay::serial
