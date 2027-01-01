// Windows-only integration workload. Uses App's worker notification and frame
// handoff. The interval begins at send() and ends with a verified output pixel.
int latency(const std::string &mode, int port, std::string expected) {
    using namespace relay;
    App app;
    app.hwnd = app.surface = CreateWindowExW(0, L"STATIC", L"Relay frame timing", WS_POPUP,
        0, 0, 640, 400, nullptr, nullptr, GetModuleHandleW(nullptr), nullptr);
    check(app.hwnd != nullptr, "No hidden target");
    app.renderer = std::make_unique<Renderer>(app.surface, true);
    app.live = true;
    bool ssh = mode == "timing-ssh";
    Terminal terminal({80,25,8,16}, [&](std::string_view b){app.link->send(b);});
    Connection con{"127.0.0.1","relay","xterm-kitty",port,ssh};
    bool dirty = false;
    Callbacks cb;
    cb.trust = [&](std::string actual){return actual == expected;};
    cb.password = [](std::string){return std::string("relay");};
    cb.data = [&](std::string_view data){terminal.feed(data);dirty=true;};
    cb.idle = [&]{
        if(dirty && !terminal.synchronized()){
            app.publish(terminal);
            dirty=false;
        }
    };
    app.link = std::make_unique<Network>(con, std::move(cb));
    app.link->resize(80,25,640,400);
    app.reader = std::thread([&]{
        app.reason = app.link->run();
        PostMessageW(app.hwnd, Done, 0, 0);
    });
    std::shared_ptr<const Image> last;
    auto nextFrame = [&](int sequence){
        auto deadline = Timer::now()+8s;
        for(;;){
            check(Timer::now() < deadline, "No frame before deadline");
            MsgWaitForMultipleObjectsEx(0,nullptr,100,QS_POSTMESSAGE,MWMO_INPUTAVAILABLE);
            MSG msg{};
            while(PeekMessageW(&msg, app.hwnd, WM_APP, WM_APP+32, PM_REMOVE)){
                check(msg.message != Done, "Disconnected early");
                if(msg.message != Update) continue;
                app.take();
                if(app.visible.images.empty() || app.visible.images[0] == last) continue;
                last=app.visible.images[0];
                check(last->w==320 && last->h==200,"Bitmap dimensions");
                auto color=uint32_t(sequence&1 ? 0xffffffffu : 0xff000000u);
                check(last->pixels[0]==color,"Wrong response order");
                check(app.renderer->draw(app.visible,8,16,false),"Offscreen render");
                check(app.renderer->readPixel(last->x*8,last->y*16)==color,"Wrong GPU pixel");
                return;
            }
        }
    };
    nextFrame(0);
    int sequence = 0;
    auto result = measure(mode+" native input to TAF response + GPU readback", 200, [&](int) {
        app.send("x");
        nextFrame(++sequence);
    });
    app.link->stop();
    app.reader.join();
    std::cout << bytes(app.renderer->name()) << " " << result << std::flush;
    DestroyWindow(app.hwnd);
    return 0;
}
