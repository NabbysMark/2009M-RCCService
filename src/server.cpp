#include "common.h"
#include "jobs.h"
#include "service_auth.h"
#include <thread>
#include <share.h>
#include <mutex>
#include <atomic>
static mutex renderMutex;
static atomic<int> clients{0};
#include "capture.h"
#include <dwmapi.h>
#pragma comment(lib,"dwmapi.lib")
static HINSTANCE serviceModule;
static DWORD studioThread;
#include "games.h"
static void headlessWindow(HWND h){
    if(!h||h==GetConsoleWindow()||GetAncestor(h,GA_ROOT)!=h||GetWindow(h,GW_OWNER))return;
    BOOL cloak=TRUE;
    DwmSetWindowAttribute(h,DWMWA_CLOAK,&cloak,sizeof(cloak));
}
static LRESULT CALLBACK onStudioMessage(int code,WPARAM wp,LPARAM lp){
    if(code>=0){
        auto msg=(CWPSTRUCT*)lp;
        if(msg->message==WM_CREATE||msg->message==WM_SHOWWINDOW)
            headlessWindow(msg->hwnd);
    }
    return CallNextHookEx(nullptr,code,wp,lp);
}
static void setServiceIcon(){
    auto icon=[](int size){
        return (HICON)LoadImageW(serviceModule,MAKEINTRESOURCEW(101),IMAGE_ICON,size,size,LR_SHARED);
    };
    HICON big=icon(GetSystemMetrics(SM_CXICON)),smallIcon=icon(GetSystemMetrics(SM_CXSMICON));
    using SetIcon=BOOL(WINAPI*)(HICON);
    auto setIcon=(SetIcon)GetProcAddress(GetModuleHandleW(L"kernel32.dll"),"SetConsoleIcon");
    if(setIcon&&big)setIcon(big);
    if(HWND console=GetConsoleWindow()){
        if(big)SendMessageW(console,WM_SETICON,ICON_BIG,(LPARAM)big);
        if(smallIcon)SendMessageW(console,WM_SETICON,ICON_SMALL,(LPARAM)smallIcon);
    }
}
#include "startup.h"
static void reply(SOCKET c,int status,string body,bool json=false){
    string msg="HTTP/1.1 "+to_string(status)+(status==200?" OK":status==202?" Accepted":" Error")+
        "\r\nConnection: close\r\nContent-Type: "+(json?"application/json":"text/plain")+"\r\nCache-Control: no-store\r\nContent-Length: "+
        to_string(body.size())+"\r\n\r\n"+body;
    for(size_t i=0;i<msg.size();){
        int n=send(c,msg.data()+i,(int)(msg.size()-i),0);if(n<=0)return;i+=n;
    }
}
static void serve(SOCKET c,const string& token){
    DWORD timeout=5000;
    for(int opt:{SO_RCVTIMEO,SO_SNDTIMEO})setsockopt(c,SOL_SOCKET,opt,(char*)&timeout,sizeof(timeout));
    string req;auto start=GetTickCount64();
    auto more=[&]{
        char buf[2048];
        int n=recv(c,buf,sizeof(buf),0);
        check(n>0&&GetTickCount64()-start<10000,"request timed out");
        req.append(buf,n);check(req.size()<=81920,"request too large");
    };
    size_t off;
    while((off=req.find("\r\n\r\n"))==string::npos)more();
    bool status=req.find("GET /ready HTTP/1.1\r\n")==0;
    string op;
    for(string name:{"OpenJob","GetJob","RenewJob","CloseJob"})
        if(req.find("POST /"+name+" HTTP/1.1\r\n")==0)op=name;
    check(status||!op.empty(),"expected POST /OpenJob, /RenewJob, /CloseJob, /GetJob or GET /ready");
    bool auth=false,jsonType=false;int length=-1;
    for(size_t pos=req.find("\r\n")+2;pos<off;){
        size_t end=req.find("\r\n",pos);
        string line=req.substr(pos,end-pos);pos=end+2;
        size_t sep=line.find(':');check(sep!=string::npos,"invalid header");
        string key=line.substr(0,sep),val=line.substr(sep+1);
        for(char& x:key)x=(char)tolower((unsigned char)x);
        val.erase(0,val.find_first_not_of(" \t"));
        check(key!="transfer-encoding"&&key!="origin","direct backend calls only");
        if(key=="authorization")auth=val=="Bearer "+token;
        if(key=="content-type"){
            for(char& x:val)x=(char)tolower((unsigned char)x);
            jsonType=val.substr(0,val.find(';'))=="application/json";
        }
        if(key=="content-length"){
            check(length==-1&&!val.empty()&&val.size()<6&&val.find_first_not_of("0123456789")==string::npos,"bad length");
            length=stoi(val);
        }
    }
    if(status){
        if(!auth){reply(c,401,"unauthorized");return;}
        if(viewportReady())reply(c,200,"ready; first frame at "+to_string(firstFrameMs.load())+" ms");
        else reply(c,503,"waiting for viewport");
        return;
    }
    check(length>0&&length<=65536,"expected 1-65536 bytes");
    off+=4;while(req.size()<off+length)more();
    if(!auth){reply(c,401,"unauthorized");return;}
    auto payload=req.substr(off,length);
    Job j{};
    if(op!="OpenJob"||jsonType||payload.find_first_not_of(" \t\r\n")==payload.find('{')){
        auto fields=jobs::Envelope(payload).read();
        auto type=op=="OpenJob"?jobs::field<string>(fields,"jobType",""):"gameserver";
        if(type=="gameserver"){
            auto result=games::control(op,move(fields));
            reply(c,result.first,move(result.second),true);
            return;
        }
        check(type=="render","unsupported jobType");
        j=jobs::renderJob(move(fields));
    }else j=parse(payload);
    unique_lock guard(renderMutex);
    auto started=GetTickCount64();
    reportLine("OpenJob");
    report("[RCC] Render %dx%d hideSky=%s\n",j.w,j.h,j.sky?"true":"false");
    try{
        auto body=run(move(j));guard.unlock();
        report("[RCC] PNG ready in %llu ms\n",GetTickCount64()-started);
        reply(c,200,move(body));
    }catch(const exception& e){
        report("[RCC] Render failed: %s\n",e.what());reply(c,503,e.what());
    }
}
// On a plain double-click, request Studio's New command once the main
// frame is ready. Respect document and script arguments from the host.
static bool plainLaunch(){
    int count=0;
    auto args=CommandLineToArgvW(GetCommandLineW(),&count);
    if(!args)return false;
    LocalFree(args);
    return count==1;
}
static BOOL CALLBACK findStudioFrame(HWND window,LPARAM param){
    if(GetWindow(window,GW_OWNER)||!IsWindowVisible(window))return TRUE;
    if(!FindWindowExW(window,nullptr,L"MDIClient",nullptr))return TRUE;
    *reinterpret_cast<HWND*>(param)=window;
    return FALSE;
}
static bool requestBlankPlace(){
    HWND frame=nullptr;
    EnumThreadWindows(studioThread,findStudioFrame,reinterpret_cast<LPARAM>(&frame));
    if(!frame||!IsWindowEnabled(frame)||viewport.load())return false;
    constexpr UINT fileNew=0xE100; // MFC ID_FILE_NEW
    return PostMessageW(frame,WM_COMMAND,fileNew,0)!=FALSE;
}
static DWORD WINAPI worker(void*){
    HANDLE stopEvent=nullptr;
    bool localTest=GetEnvironmentVariableA("RCC_TEST_CLIENT",nullptr,0)>1;
    char channel[100]{};
    if(GetEnvironmentVariableA("RCC_GAME_CHANNEL",channel,sizeof(channel))){
        SetEnvironmentVariableA("RCC_GAME_CHANNEL",nullptr);
        launchTick=GetTickCount64();
        return games::child(channel);
    }
    char stamp[32]{};
    GetEnvironmentVariableA("RCC_START_MS",stamp,sizeof(stamp));
    launchTick=*stamp?_strtoui64(stamp,nullptr,10):GetTickCount64();
    bool headless=GetEnvironmentVariableA("RCC_HEADLESS",nullptr,0)>1;
    if(AllocConsole()||GetConsoleWindow()){
        SetConsoleTitleW(headless?L"RCCService | Headless":L"RCCService | Debug");
        setServiceIcon();
        HANDLE input=GetStdHandle(STD_INPUT_HANDLE);
        DWORD mode=0;
        if(GetConsoleMode(input,&mode))
            SetConsoleMode(input,(mode|ENABLE_EXTENDED_FLAGS)&~ENABLE_QUICK_EDIT_MODE);
        FILE* out=nullptr;
        freopen_s(&out,"CONOUT$","w",stdout);
    }
    setvbuf(stdout,nullptr,_IONBF,0);
    try{
        wchar_t path[MAX_PATH]{};
        DWORD length=GetModuleFileNameW(serviceModule,path,MAX_PATH);
        if(length&&length<MAX_PATH){
            wstring log(path);
            log.resize(log.rfind(L'\\')+1);
            log+=localTest?L"RCCService-test.log":L"RCCService.log";
            renderLog=_wfsopen(log.c_str(),L"w",_SH_DENYWR);
        }
        reportLine("Initializing Roblox Web Service");
        if(headless){
            check(SetWindowsHookExW(WH_CALLWNDPROC,onStudioMessage,nullptr,studioThread)!=nullptr,"headless mode unavailable");
            stopEvent=CreateEventW(nullptr,TRUE,FALSE,localTest?L"Local\\RCCService-64990-stop":L"Local\\RCCService-64989-stop");
            check(stopEvent&&GetLastError()!=ERROR_ALREADY_EXISTS,"another headless RCC is already running");
        }
        bool supplied=GetEnvironmentVariableA("RCC_TOKEN",nullptr,0)>1;
        const string token=auth::token(localTest);
        WSADATA data{};check(!WSAStartup(MAKEWORD(2,2),&data),"winsock failed");
        Gdiplus::GdiplusStartupInput input;ULONG_PTR cookie;
        check(Gdiplus::GdiplusStartup(&cookie,&input,nullptr)==Gdiplus::Ok,"GDI+ failed");
        SOCKET listener=socket(AF_INET,SOCK_STREAM,IPPROTO_TCP);
        BOOL exclusive=TRUE;
        setsockopt(listener,SOL_SOCKET,SO_EXCLUSIVEADDRUSE,(char*)&exclusive,sizeof(exclusive));
        sockaddr_in a{};a.sin_family=AF_INET;a.sin_port=htons(localTest?64990:64989);a.sin_addr.s_addr=htonl(INADDR_LOOPBACK);
        check(bind(listener,(sockaddr*)&a,sizeof(a))==0,"port unavailable");
        install();
        games::channel=&games::studioOutput;
        try{games::installOutput();}
        catch(const exception& e){report("[RCC] Studio output unavailable: %s\n",e.what());}
        check(!listen(listener,16),"listen failed");
        int addrSize=sizeof(a);
        check(getsockname(listener,(sockaddr*)&a,&addrSize)==0,"port lookup failed");
        report("Service Started on port %u\n",unsigned(ntohs(a.sin_port)));
        if(!supplied)reportLine(localTest?"[RCC] Using protected test token":
            "[RCC] Using protected token in %LOCALAPPDATA%\\2009M-RCCService\\token.dpapi");
        HWND lastRoot=nullptr;
        bool needPlace=plainLaunch();
        auto began=GetTickCount64();
        for(;;){
            games::flushStudioOutput();
            if(needPlace){
                if(viewport.load())needPlace=false;
                else if(GetTickCount64()-began>30000){
                    reportLine("[RCC] No viewport yet. Open a blank place with Ctrl+N.");
                    needPlace=false;
                }else if(GetTickCount64()-began>1500&&requestBlankPlace()){
                    reportLine("[RCC] Requested a blank place.");
                    needPlace=false;
                }
            }
            if(stopEvent){
                HWND root=GetAncestor(viewport.load(),GA_ROOT);
                if(root&&root!=lastRoot){
                    lastRoot=root;
                    headlessWindow(root);
                    DWORD cloaked=0;
                    if(FAILED(DwmGetWindowAttribute(root,DWMWA_CLOAKED,&cloaked,sizeof(cloaked)))||!cloaked){
                        reportLine("[RCC] Cannot hide Studio on this desktop. Stopping headless mode.");
                        break;
                    }
                }
                if(WaitForSingleObject(stopEvent,0)==WAIT_OBJECT_0)break;
            }
            fd_set incoming;FD_ZERO(&incoming);FD_SET(listener,&incoming);
            timeval tv{0,200000};
            int count=select(0,&incoming,nullptr,nullptr,&tv);
            if(count==SOCKET_ERROR)break;
            if(count==0)continue;
            SOCKET c=accept(listener,nullptr,nullptr);if(c==INVALID_SOCKET)break;
            if(clients>=32){closesocket(c);continue;}
            ++clients;
            try{
                thread([c,key=string(token)]{
                    try{serve(c,key);}catch(const exception& e){reply(c,400,e.what());}
                    closesocket(c);
                    --clients;
                }).detach();
            }catch(...){closesocket(c);--clients;}
        }
        closesocket(listener);
        while(clients)Sleep(25);
    }catch(const exception& e){report("[RCC] Startup failed: %s\n",e.what());if(stopEvent)ExitProcess(1);return 1;}
    if(stopEvent){reportLine("Service stopped");CloseHandle(stopEvent);ExitProcess(0);}
    return 0;
}
extern "C" void __cdecl RccEntry(){}
BOOL WINAPI DllMain(HINSTANCE module,DWORD reason,LPVOID){
    if(reason==DLL_PROCESS_ATTACH){
        serviceModule=module;
        studioThread=GetCurrentThreadId();
        // Stay inert outside the supported x86 client, including PE inspection tools.
        const auto image=reinterpret_cast<const BYTE*>(GetModuleHandleW(nullptr));
        const auto dos=reinterpret_cast<const IMAGE_DOS_HEADER*>(image);
        const auto nt=reinterpret_cast<const IMAGE_NT_HEADERS32*>(image+dos->e_lfanew);
        // The original client and the supplied import-edited copy contain
        // identical .text bytes. The latter reports the file-aligned size.
        const auto text=IMAGE_FIRST_SECTION(nt);
        if(nt->FileHeader.Machine!=IMAGE_FILE_MACHINE_I386 ||
           nt->FileHeader.TimeDateStamp!=0x4a3bc38b ||
           nt->OptionalHeader.AddressOfEntryPoint!=0x31a766 ||
           nt->OptionalHeader.ImageBase!=0x400000 ||
           !nt->FileHeader.NumberOfSections ||
           memcmp(text->Name,".text\0\0\0",8)!=0 ||
           text->VirtualAddress!=0x1000 || text->SizeOfRawData!=0x49c600 ||
           (text->Misc.VirtualSize!=0x49c454 && text->Misc.VirtualSize!=0x49c600)){
            OutputDebugStringA("RCC: unsupported host image, expected 0.16.11.1");
            return TRUE;
        }
        if(!installStartup())OutputDebugStringA("RCC: using original performance counter order");
        HANDLE thread=CreateThread(nullptr,0,worker,nullptr,0,nullptr);
        if(!thread)return FALSE;
        CloseHandle(thread);
    }
    return TRUE;
}
