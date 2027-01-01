#pragma once
#include "config.hpp"
#include <windowsx.h>
namespace relay {
inline bool down(int key) { return GetKeyState(key) < 0; }
inline unsigned mods() {
    return (down(VK_SHIFT) ? 1 : 0) | (down(VK_MENU) ? 2 : 0) | (down(VK_CONTROL) ? 4 : 0);
}
struct Key {
    int value = 0;
    char final = 'u';
    std::string encode(int phase, int flags, unsigned mask) const {
        std::string r = "\x1b[" + std::to_string(value) + ";" + std::to_string(1 + mask);
        if (flags & 2)
            r += ":" + std::to_string(phase);
        return r + final;
    }
};
struct Keys {
    std::array<Key, 512> held{};
    Sender send;
    int mask = 0;
    void release() {
        for (auto &key : held)
            if (key.value) {
                if (mask & 2)
                    send(key.encode(3, mask, 0));
                key = {};
            }
    }
    void mode(int flags) {
        if (flags != mask) {
            held.fill({});
            mask = flags;
        }
    }
    bool handle(WPARAM vk, LPARAM code, bool up, bool appCursor) {
        auto id = (code >> 16) & 511;
        unsigned mod = mods();
        auto &current = held[id];
        if (up) {
            if (current.value) {
                send(current.encode(3, mask, mod));
                current = {};
                return true;
            }
            return false;
        }
        if (vk == VK_F4 && (mod & 2))
            return false;
        if (vk == VK_PACKET || vk == VK_PROCESSKEY)
            return false;
        bool repeat = (code >> 30) & 1;
        if (current.value) {
            send(current.encode(2, mask, mod));
            return true;
        }
        Key key;
        switch (vk) {
        case VK_UP:
            key = {1, 'A'};
            break;
        case VK_DOWN:
            key = {1, 'B'};
            break;
        case VK_RIGHT:
            key = {1, 'C'};
            break;
        case VK_LEFT:
            key = {1, 'D'};
            break;
        case VK_HOME:
            key = {1, 'H'};
            break;
        case VK_END:
            key = {1, 'F'};
            break;
        case VK_INSERT:
            key = {2, '~'};
            break;
        case VK_DELETE:
            key = {3, '~'};
            break;
        case VK_PRIOR:
            key = {5, '~'};
            break;
        case VK_NEXT:
            key = {6, '~'};
            break;
        case VK_F1:
        case VK_F2:
        case VK_F3:
        case VK_F4:
            key = {1, char('P' + (vk - VK_F1))};
            if (mask && vk == VK_F3)
                key = {13, '~'};
            break;
        case VK_F5:
        case VK_F6:
        case VK_F7:
        case VK_F8:
        case VK_F9:
        case VK_F10:
        case VK_F11:
        case VK_F12: {
            const int table[] = {15, 17, 18, 19, 20, 21, 23, 24};
            key = {table[vk - VK_F5], '~'};
            break;
        }
        case VK_ESCAPE:
            key = {27};
            break;
        case VK_RETURN:
            key = {13};
            break;
        case VK_TAB:
            key = {9};
            break;
        case VK_BACK:
            key = {127};
            break;
        case VK_SHIFT:
        case VK_CONTROL:
        case VK_MENU:
            if (!(mask & 8))
                return false;
            key = {vk == VK_SHIFT     ? (id == 54 ? 57447 : 57441)
                   : vk == VK_CONTROL ? ((id & 256) ? 57448 : 57442)
                                      : ((id & 256) ? 57449 : 57443)};
            break;
        default: {
            if (!(mask & 8) && (!(mask & 1) || !(mod & 6)))
                return false;
            if (vk >= 'A' && vk <= 'Z')
                key = {int(vk) + 32};
            else if (vk >= '0' && vk <= '9')
                key = {int(vk)};
            else {
                BYTE state[256] = {};
                wchar_t buf[8] = {};
                int n = ToUnicodeEx(UINT(vk), UINT(id & 255), state, buf, 8, 4, GetKeyboardLayout(0));
                if (n != 1 || buf[0] < 32 || buf[0] >= 0xd800)
                    return false;
                key = {int(buf[0])};
            }
        }
        }
        if (mask && (key.final != 'u' || (mask & 8) || mod || vk == VK_ESCAPE)) {
            if ((mask & 2) && repeat)
                return true;
            if (mask & 2)
                current = key;
            send(key.encode(repeat ? 2 : 1, mask, mod));
            return true;
        }
        if (key.final == 'u') {
            if (vk == VK_TAB && mod == 1) {
                send("\x1b[Z");
                return true;
            }
            if (vk == VK_BACK) {
                send("\x7f");
                return true;
            }
            if (vk == VK_ESCAPE) {
                send("\x1b");
                return true;
            }
            return false;
        }
        bool ss3 = key.final != '~' && (appCursor || vk >= VK_F1) && mod == 0;
        std::string out = ss3 ? "\x1bO" : "\x1b[";
        if (key.final == '~' || mod)
            out += std::to_string(key.value);
        if (mod)
            out += ";" + std::to_string(mod + 1);
        send(out + key.final);
        return true;
    }
};
inline void appendGlyph(std::wstring& text,char32_t v) {
    if (v>0xFFFF && v<=0x10FFFF) {
        v-=0x10000;
        text+=wchar_t(0xd800+(v>>10));
        text+=wchar_t(0xdc00+(v&1023));
    } else text+=wchar_t(v?v:32);
}
inline std::wstring rowText(const Frame& f,int y,int left,int right) {
    std::wstring out;
    if(y<0||y>=f.rows)return out;
    for(int i=std::max(0,left);i<=std::min(f.cols-1,right);++i){
        const Cell& c=f.cells[y*f.cols+i];
        if(c.attr&32)continue;
        appendGlyph(out,c.ch);
        for(auto mark:c.mark)if(mark)appendGlyph(out,mark);
    }
    return out;
}
inline std::wstring contents(const Frame &frame) {
    std::wstring text;
    for (int y = 0; y < frame.rows; y++) {
        size_t begin = text.size();
        text+=rowText(frame,y,0,frame.cols-1);
        while (text.size() > begin && text.back() == L' ')
            text.pop_back();
        text += L"\r\n";
    }
    return text;
}
inline void copyText(HWND h, std::wstring text) {
    if (!OpenClipboard(h))
        return;
    auto n = (text.size() + 1) * sizeof(wchar_t);
    HGLOBAL mem = GlobalAlloc(GMEM_MOVEABLE, n);
    if (mem) {
        if (auto ptr = GlobalLock(mem)) {
            CopyMemory(ptr, text.c_str(), n);
            GlobalUnlock(mem);
            EmptyClipboard();
            if (SetClipboardData(CF_UNICODETEXT, mem))
                mem = nullptr;
        }
        if (mem)
            GlobalFree(mem);
    }
    CloseClipboard();
}
inline std::wstring getText(HWND h) {
    std::wstring text;
    if (!OpenClipboard(h))
        return text;
    if (auto mem = GetClipboardData(CF_UNICODETEXT)) {
        if (auto str = static_cast<const wchar_t *>(GlobalLock(mem))) {
            text.assign(str, wcsnlen(str, std::min<size_t>(GlobalSize(mem) / 2, 65536)));
            GlobalUnlock(mem);
        }
    }
    CloseClipboard();
    return text;
}
} // namespace relay
