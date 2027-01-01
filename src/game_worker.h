#pragma once
#include <iphlpapi.h>
#pragma comment(lib,"iphlpapi.lib")
namespace games {
constexpr int capacity=64;
struct Channel {
    int port,place;
    char id[65],origin[256],placeUrl[2049];
    volatile LONG state,writing,count;
    char lines[capacity][512];
};
static Channel* channel;
static void emit(const char* msg,size_t len){
    if(InterlockedCompareExchange(&channel->writing,1,0))return;
    auto& line=channel->lines[(unsigned)channel->count%capacity];
    size_t n=strnlen_s(msg,min(len,sizeof(line)-1));
    for(size_t i=0;i<n;++i)line[i]=(msg[i]>=32&&msg[i]<=126)?msg[i]:' ';
    line[n]=0;
    InterlockedIncrement(&channel->count);
    InterlockedExchange(&channel->writing,0);
}
// RBX StandardOut for the supported VC90 client.
using Output=void(__thiscall*)(void*,int,const VC90String*);
static Output output;
static void __fastcall onOutput(void* self,void*,int kind,const VC90String* msg){
    const DWORD* data=msg->words;
    const char* text=data[6]<16?(const char*)(data+1):(const char*)data[1];
    if(data[5]&&data[5]<=data[6])emit(text,data[5]);
    output(self,kind,msg);
}
static void installOutput(){
    output=(Output)((BYTE*)GetModuleHandleA(nullptr)+0x1e20e0);
    check(!DetourTransactionBegin(),"output transaction failed");
    if(DetourUpdateThread(GetCurrentThread())||DetourAttach((PVOID*)&output,onOutput)){
        DetourTransactionAbort();throw runtime_error("output attach failed");
    }
    check(!DetourTransactionCommit(),"output commit failed");
}
// Keep console and disk writes off Studio's output thread.
static Channel studioOutput{};
template<class Sink>
static void drainOutput(Channel& source,unsigned& cursor,Sink sink){
    char batch[capacity][512];
    unsigned n=0;
    if(InterlockedCompareExchange(&source.writing,1,0))return;
    unsigned total=(unsigned)source.count;
    if(total-cursor>capacity)cursor=total-capacity;
    while(cursor!=total){
        memcpy(batch[n],source.lines[cursor++%capacity],512);
        batch[n++][511]=0;
    }
    InterlockedExchange(&source.writing,0);
    for(unsigned i=0;i<n;++i)sink(batch[i]);
}
static void flushStudioOutput(){
    static unsigned cursor=0;
    drainOutput(studioOutput,cursor,[](const char* line){report("[Studio] %s\n",line);});
}
static bool ownsPort(int port){
    DWORD size=0;
    GetExtendedUdpTable(nullptr,&size,FALSE,AF_INET,UDP_TABLE_OWNER_PID,0);
    vector<BYTE> bytes(size);
    if(!size||GetExtendedUdpTable(bytes.data(),&size,FALSE,AF_INET,UDP_TABLE_OWNER_PID,0))return false;
    auto table=(MIB_UDPTABLE_OWNER_PID*)bytes.data();
    for(DWORD i=0;i<table->dwNumEntries;++i){
        auto& row=table->table[i];
        if(row.dwOwningPid==GetCurrentProcessId()&&ntohs((u_short)row.dwLocalPort)==port)return true;
    }
    return false;
}
// -No3D creates a hidden Studio document without a swap chain.
static BOOL CALLBACK findGameDocument(HWND frame,LPARAM result){
    if(GetWindow(frame,GW_OWNER))return TRUE;
    HWND mdi=FindWindowExW(frame,nullptr,L"MDIClient",nullptr);
    DWORD_PTR doc=0;
    if(!mdi||!SendMessageTimeoutW(mdi,WM_MDIGETACTIVE,0,0,SMTO_ABORTIFHUNG|SMTO_BLOCK,500,&doc)||
       !doc||!IsWindow(reinterpret_cast<HWND>(doc)))return TRUE;
    *reinterpret_cast<HWND*>(result)=frame;
    return FALSE;
}
static DWORD child(const char* name){
    HANDLE mem=OpenFileMappingA(FILE_MAP_ALL_ACCESS,FALSE,name);
    if(!mem)ExitProcess(8);
    channel=(Channel*)MapViewOfFile(mem,FILE_MAP_ALL_ACCESS,0,0,sizeof(Channel));
    CloseHandle(mem);
    if(!channel)ExitProcess(8);
    try{
        char base[256]{},id[65]{};
        memcpy(base,channel->origin,sizeof(base)-1);
        memcpy(id,channel->id,sizeof(id)-1);
        const string origin(base);
        const int port=channel->port,place=channel->place;
        check((origin.rfind("https://",0)==0||origin.rfind("http://",0)==0)&&
            origin.find_first_not_of("abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789.-:",origin.find("//")+2)==string::npos
            &&port>=1024&&port<=65535&&place>0,"invalid game configuration");
        string placeUrl(channel->placeUrl,strnlen_s(channel->placeUrl,sizeof(channel->placeUrl)));
        validatePlace(placeUrl,origin);
        suppressGui=true;
        install(false);
        installOutput();
        auto deadline=GetTickCount64()+40000;
        while(!mainWindow&&GetTickCount64()<deadline){
            EnumThreadWindows(studioThread,findGameDocument,reinterpret_cast<LPARAM>(&mainWindow));
            if(!mainWindow)Sleep(25);
        }
        check(mainWindow!=nullptr,"No3D Studio document unavailable");
        auto resource=FindResourceA(serviceModule,MAKEINTRESOURCEA(102),MAKEINTRESOURCEA(10));
        check(resource!=nullptr,"server.lua missing");
        auto data=(const char*)LockResource(LoadResource(serviceModule,resource));
        check(data!=nullptr,"server.lua unavailable");
        sceneCommand="local port="+to_string(port)+"\nlocal placeId="+to_string(place)+
            "\nlocal placeUrl='"+placeUrl+"'\nlocal baseUrl='"+origin+"'\n"+string(data,SizeofResource(serviceModule,resource));
        check(command(10),"Studio rejected server.lua");
        check(command(1),"Game Layout unavailable");
        SetWindowTextA(mainWindow,(string("RCC Gameserver | ")+id).c_str());
        for(int i=0;i<100&&!ownsPort(port);++i)Sleep(50);
        check(ownsPort(port),"NetworkServer did not bind UDP port");
        InterlockedExchange(&channel->state,1);
        while(IsWindow(mainWindow)&&ownsPort(port))Sleep(1000);
        throw runtime_error("Studio window or game port closed");
    }catch(const exception& e){
        emit(e.what(),strlen(e.what()));
        InterlockedExchange(&channel->state,-1);
        return 1; // Manager collects final output and closes the process group.
    }
}
}
