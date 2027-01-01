// Optional QA-only capture of local D3D surfaces. No external sessions, user profile or desktop capture.
// Each frame stores a full XOR delta compressed with zlib, preceded by a hold count in 30 Hz ticks.
if(argc==2 && std::string_view(argv[1])=="--tour"){
    const uint32_t w=a.size.cols*a.size.cw, h=a.size.rows*a.size.ch;
    std::ofstream movie("tour.dat",std::ios::binary);
    auto put=[&](uint32_t x){movie.write(reinterpret_cast<const char*>(&x),4);};
    put(w);put(h);
    std::vector<uint32_t> previous(w*h),delta(w*h),pixel;
    std::vector<uint8_t> bytes(compressBound(w*h*4));
    int ticks=0, captures=0;
    auto sample=[&](int hold){
        a.paint();
        auto &target=view.scene.active()?view.scene.blended:a.visible;
        check(!view.failed && a.renderer->capture(target, a.size.cw,a.size.ch,pixel) && pixel.size()==w*h,"tour");
        for(size_t i=0;i<pixel.size();i++)delta[i]=pixel[i]^previous[i];
        previous.swap(pixel);
        uLongf length=bytes.size();
        check(compress2(bytes.data(),&length,reinterpret_cast<Bytef*>(delta.data()),4*delta.size(),5)==Z_OK,"zlib");
        put(hold);put(length);movie.write(reinterpret_cast<const char*>(bytes.data()),length);
        ticks+=hold;++captures;
    };
    auto animate=[&](int endHold){
        if(view.scene.active()){
            int duration=view.scene.duration;
            for(int i=1;i*1000<duration*30;i++){
                view.scene.began=GetTickCount64()-i*1000/30;
                a.advanceTransition();
                sample(1);
            }
        }
        a.endTransition();
        sample(endHold);
    };
    sample(33);
    key(VK_F8);animate(36);
    click(522);sample(18);
    click(523);sample(18);
    click(521);sample(24);
    click(542);click(553);click(510);sample(24);
    key(VK_F2);animate(32);
    key(VK_F5);animate(23);
    for(int id : {321,322,323}){ click(id);sample(30); }
    auto path=[]{
        wchar_t b[4096]{};GetModuleFileNameW(nullptr,b,4096);
        return fs::path(b).parent_path().parent_path()/"assets"/"Northstar.qwk";
    }();
    std::wstring error;
    check(view.mail.open(path,error),"open tour packet");
    key(VK_F3);animate(33);key(VK_RETURN);sample(34);
    key('R');sample(10);
    for(auto c:std::wstring(L"I read mine on the ferry.")){
        SendMessageW(a.hwnd,WM_CHAR,c,1);
        sample(2);
    }
    sample(16);key(VK_F9);
    check(view.post.queue.size()==1,"tour reply");
    sample(41);
    movie.close();
    check(movie.good(),"write capture");
    view.post={};
    host.shutdown();
    std::cout<<"PASS local tour "<<w<<"x"<<h<<" "<<ticks<<" ticks "<<captures<<" captures\n";
    return 0;
}
