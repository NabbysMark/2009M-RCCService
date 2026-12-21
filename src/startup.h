#pragma once
#include <pdh.h>
#include <pdhmsg.h>
#include <intrin.h>
#pragma comment(lib,"pdh.lib")

// Keep the full MULTI_SZ as a fallback. Equal-name instances must retain
// their order because Studio derives their counter indices by counting.
inline unsigned prioritizeClient(char* list,size_t capacity){
    size_t front=0;
    unsigned matches=0;
    char path[MAX_PATH]{};
    DWORD length=GetModuleFileNameA(nullptr,path,MAX_PATH);
    if(!length||length>=MAX_PATH)return 0;
    char* filename=strrchr(path,'\\');
    filename=filename?filename+1:path;
    if(char* ext=strrchr(filename,'.'))*ext=0;
    for(size_t pos=0;pos<capacity&&list[pos];){
        size_t len=strnlen_s(list+pos,capacity-pos);
        if(len>=capacity-pos)break;
        size_t next=pos+len+1;
        if(!_stricmp(list+pos,filename)){
            std::rotate(list+front,list+pos,list+next);
            front+=len+1;
            ++matches;
        }
        pos=next;
    }
    return matches;
}
#ifndef TEST_SERVER
static auto enumItems=&PdhEnumObjectItemsA;
static void* clientCounterCaller;
static PDH_STATUS WINAPI clientItems(LPCSTR source,LPCSTR machine,LPCSTR object,
    LPSTR counters,LPDWORD counterSize,LPSTR instances,LPDWORD instanceSize,DWORD detail,DWORD flags){
    bool target=_ReturnAddress()==clientCounterCaller&&instances&&instanceSize&&
        !machine&&!source&&object&&!_stricmp(object,"Process");
    DWORD capacity=target?*instanceSize:0;
    auto result=enumItems(source,machine,object,counters,counterSize,instances,instanceSize,detail,flags);
    // The client omits the counter-name buffer, so PDH_MORE_DATA is normal
    // even when the independent instance buffer is complete.
    if(target&&(result==ERROR_SUCCESS||(result==PDH_MORE_DATA&&!counters))&&
       *instanceSize>=2&&*instanceSize<=capacity&&
       instances[*instanceSize-1]==0&&instances[*instanceSize-2]==0)
        prioritizeClient(instances,*instanceSize);
    return result;
}
static bool installStartup(){
    // The verified x86 build calls PDH before its main window is created.
    clientCounterCaller=(BYTE*)GetModuleHandleW(nullptr)+0x30adf3;
    if(DetourTransactionBegin())return false;
    if(DetourUpdateThread(GetCurrentThread())||DetourAttach((PVOID*)&enumItems,clientItems)){
        DetourTransactionAbort();return false;
    }
    return !DetourTransactionCommit();
}
#endif
