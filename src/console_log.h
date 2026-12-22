#pragma once
#include <windows.h>
#include <cstdio>
#include <cstdarg>

// Quick Edit can block a console write until the user clears the selection.
// Only this process-lifetime writer touches CONOUT$. Never hold the queue
// lock across a write, and keep the independent disk log complete.
namespace consoleLog {
constexpr unsigned capacity=1024;
struct Queue {
    SRWLOCK lock=SRWLOCK_INIT;
    HANDLE wake=nullptr,output=nullptr;
    unsigned first=0,count=0,skipped=0;
    char lines[capacity][2048];
};
inline Queue* active=nullptr;

inline void write(HANDLE output,const char* text){
    DWORD sent=0;
    for(DWORD left=DWORD(strlen(text));left;left-=sent,text+=sent)
        if(!WriteFile(output,text,left,&sent,nullptr)||!sent)break;
}
inline DWORD WINAPI writer(void* context){
    auto& q=*static_cast<Queue*>(context);
    while(WaitForSingleObject(q.wake,INFINITE)==WAIT_OBJECT_0){
        for(;;){
            char line[2048];
            AcquireSRWLockExclusive(&q.lock);
            if(!q.count){ReleaseSRWLockExclusive(&q.lock);break;}
            unsigned missed=q.skipped;
            q.skipped=0;
            strcpy_s(line,q.lines[q.first]);
            q.first=(q.first+1)%capacity;
            --q.count;
            ReleaseSRWLockExclusive(&q.lock);
            if(missed){
                char msg[100];
                sprintf_s(msg,"[RCC] Skipped %u console lines. See the service log.\r\n",missed);
                write(q.output,msg);
            }
            write(q.output,line);
        }
    }
    return 0;
}
inline bool start(Queue& q,HANDLE output){
    q.output=output;
    q.wake=CreateEventW(nullptr,FALSE,FALSE,nullptr);
    if(!q.wake)return false;
    HANDLE thread=CreateThread(nullptr,0,writer,&q,0,nullptr);
    if(!thread){CloseHandle(q.wake);return false;}
    CloseHandle(thread);
    active=&q;
    return true;
}
inline void configure(){
    HANDLE output=CreateFileW(L"CONOUT$",GENERIC_READ|GENERIC_WRITE,FILE_SHARE_READ|FILE_SHARE_WRITE,
                              nullptr,OPEN_EXISTING,0,nullptr);
    if(output==INVALID_HANDLE_VALUE)return;
    static Queue queue;
    if(!start(queue,output)){CloseHandle(output);return;}
    CONSOLE_SCREEN_BUFFER_INFO info{};
    if(GetConsoleScreenBufferInfo(output,&info)&&info.dwSize.Y<10000)
        SetConsoleScreenBufferSize(output,{info.dwSize.X,10000});
    HANDLE input=CreateFileW(L"CONIN$",GENERIC_READ|GENERIC_WRITE,FILE_SHARE_READ|FILE_SHARE_WRITE,
                             nullptr,OPEN_EXISTING,0,nullptr);
    if(input!=INVALID_HANDLE_VALUE){
        DWORD mode=0;
        if(GetConsoleMode(input,&mode))
            SetConsoleMode(input,(mode|ENABLE_EXTENDED_FLAGS|ENABLE_QUICK_EDIT_MODE)&~ENABLE_MOUSE_INPUT);
        CloseHandle(input);
    }
}
inline void print(const char* fmt,va_list args){
    if(!active){vprintf(fmt,args);return;}
    auto& q=*active;
    AcquireSRWLockExclusive(&q.lock);
    if(q.count==capacity){
        q.first=(q.first+1)%capacity;
        --q.count;
        ++q.skipped;
    }
    auto& line=q.lines[(q.first+q.count++)%capacity];
    _vsnprintf_s(line,sizeof(line)-1,_TRUNCATE,fmt,args);
    size_t n=strlen(line);
    if(n&&line[n-1]=='\n'&&(n==1||line[n-2]!='\r')){
        line[n-1]='\r';line[n]='\n';line[n+1]=0;
    }
    ReleaseSRWLockExclusive(&q.lock);
    SetEvent(q.wake);
}
}
