// Optional interactive test. Only operate on the common file dialog created
// by this test thread and only accept our exact path under the scratch profile.
struct SaveDialogTest {
    static inline std::wstring destination;
    static inline bool cancel, accepted;
    static inline int tries;
    static inline HWND owner, target;
    static BOOL CALLBACK choose(HWND h,LPARAM){
        wchar_t cls[64]{},field[4096]{};
        if(!IsWindowVisible(h) || !IsWindowEnabled(h))return TRUE;
        GetClassNameW(h,cls,64);
        if(std::wstring_view(cls)!=L"Edit")return TRUE;
        GetWindowTextW(h,field,4096);
        std::wstring_view value(field);
        if(value==L"NORTH.REP" || value==L"NORTH" || value==destination){
            target=h;return FALSE;
        }
        return TRUE;
    }
    static void CALLBACK inspect(HWND, UINT, UINT_PTR timer, DWORD) {
        auto dlg=GetActiveWindow();
        if (!dlg || dlg==owner || GetWindowThreadProcessId(dlg,nullptr)!=GetCurrentThreadId())return;
        wchar_t title[256]{}, cls[128]{};
        GetWindowTextW(dlg,title,256);
        GetClassNameW(dlg,cls,128);
        if (std::wstring_view(cls)!=L"#32770" ||
            std::wstring_view(title)!=L"Export replies locally to a new .REP file")return;
        if(cancel || ++tries>12) {
            KillTimer(nullptr,timer);
            PostMessageW(dlg,WM_COMMAND,IDCANCEL,0);
            return;
        }
        if(!target || !IsWindow(target) || !IsChild(dlg,target)){
            target=nullptr;
            EnumChildWindows(dlg,choose,0);
        }
        auto edit=target;
        if(!edit)return;
        if(tries==1 || GetWindowTextLengthW(edit)!=int(destination.size())){
            SetFocus(edit);
            SendMessageW(edit,EM_SETSEL,0,-1);
            SendMessageW(edit,EM_REPLACESEL,TRUE,LPARAM(destination.c_str()));
            std::cout<<"Set isolated test packet path in Save dialog.\n";
            return;
        }
        wchar_t actual[4096]{};
        GetWindowTextW(edit,actual,4096);
        if(std::wstring_view(actual)!=destination)return;
        KillTimer(nullptr,timer);
        accepted=true;
        PostMessageW(dlg,WM_COMMAND,MAKEWPARAM(IDOK,BN_CLICKED),LPARAM(GetDlgItem(dlg,IDOK)));
    }
    static void run(App &a, const fs::path& file, bool abort){
        destination=file.wstring();owner=a.host;cancel=abort;target=nullptr;tries=0;accepted=false;
        UINT_PTR timer=SetTimer(nullptr,0,180,inspect);
        check(timer!=0,"save timer");
        a.localAction(44);
        KillTimer(nullptr,timer);
        if(!abort)check(accepted,"save dialog controls");
    }
};
