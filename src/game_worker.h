#pragma once
#include <iphlpapi.h>
#pragma comment(lib,"iphlpapi.lib")
namespace games {
constexpr int capacity=64;
struct Channel {
    int port,place;
    char id[65],origin[256],placeUrl[2049],placeOrigin[256];
    volatile LONG state,writing,count;
    char lines[capacity][512];
};
static Channel* channel;
static void validatePlace(const string& url,const string& allowed){
    if(url.empty())return;
    check(url.size()<=2048&&url.find_first_not_of(
        "abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789.-_~/?&=+%:")==string::npos,
        "invalid placeUrl characters");
    if(url.rfind("rbxasset://",0)==0){
        string file=url.substr(11);
        check(file.size()>5&&file.size()<=120&&file.substr(file.size()-5)==".rbxl"&&
            file.find_first_not_of("abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789_-.",0)==string::npos
            &&file.find("..")==string::npos,"expected rbxasset://filename.rbxl");
        return;
    }
    check(url.rfind(allowed+"/",0)==0&&url.size()>allowed.size()+1,
        "placeUrl must use the configured place origin or rbxasset://filename.rbxl");
}
static void emit(const char* msg,size_t len){
    if(InterlockedCompareExchange(&channel->writing,1,0))return;
    auto& line=channel->lines[(unsigned)channel->count%capacity];
    size_t n=strnlen_s(msg,min(len,sizeof(line)-1));
    for(size_t i=0;i<n;++i)line[i]=(msg[i]>=32&&msg[i]<=126)?msg[i]:' ';
    line[n]=0;
    InterlockedIncrement(&channel->count);
    InterlockedExchange(&channel->writing,0);
}
// RBX StandardOut, verified for the launcher's pinned VC90 build.
using Output=void(__thiscall*)(void*,int,const VC90String*);
static Output output;
static void __fastcall onOutput(void* self,void*,int kind,const VC90String* msg){
    const DWORD* data=msg->words;
    const char* text=data[6]<16?(const char*)(data+1):(const char*)data[1];
    if(data[5]&&data[5]<=data[6])emit(text,data[5]);
    output(self,kind,msg);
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
        string placeOrigin(channel->placeOrigin,strnlen_s(channel->placeOrigin,sizeof(channel->placeOrigin)));
        validatePlace(placeUrl,placeOrigin);
        suppressGui=true;
        install();
        output=(Output)((BYTE*)GetModuleHandleA(nullptr)+0x1e20e0);
        check(!DetourTransactionBegin(),"output transaction failed");
        if(DetourUpdateThread(GetCurrentThread())||DetourAttach((PVOID*)&output,onOutput)){
            DetourTransactionAbort();throw runtime_error("output attach failed");
        }
        check(!DetourTransactionCommit(),"output commit failed");
        while(!viewportReady())Sleep(25);
        mainWindow=GetAncestor(viewport.load(),GA_ROOT);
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
