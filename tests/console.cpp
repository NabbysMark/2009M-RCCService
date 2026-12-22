// Build from the project root in an x86 Visual Studio command prompt:
// cl /EHsc /std:c++17 tests\console.cpp /Foout\console.obj /Feout\console.exe user32.lib
#include "../src/common.h"
#include <cassert>
#include <thread>

static int consoleTest(){
    consoleLog::configure();
    if(!consoleLog::active)return 1;
    DWORD mode=0;
    HANDLE input=GetStdHandle(STD_INPUT_HANDLE);
    if(!GetConsoleMode(input,&mode)||!(mode&ENABLE_QUICK_EDIT_MODE)||(mode&ENABLE_MOUSE_INPUT))return 2;
    HANDLE out=consoleLog::active->output;
    CONSOLE_SCREEN_BUFFER_INFO info{};
    if(!GetConsoleScreenBufferInfo(out,&info)||info.dwSize.Y<10000)return 3;
    for(int i=0;i<200;++i)report("Line %d\n",i);
    for(int i=0;i<200&&info.dwCursorPosition.Y<200;++i){
        Sleep(10);
        if(!GetConsoleScreenBufferInfo(out,&info))return 4;
    }
    if(info.dwCursorPosition.Y<200)return 5;
    SMALL_RECT top=info.srWindow;
    top.Bottom-=top.Top;top.Top=0;
    if(!SetConsoleWindowInfo(out,TRUE,&top))return 6;
    char line[7]{};
    DWORD n=0;
    if(!ReadConsoleOutputCharacterA(out,line,6,{0,0},&n)||strcmp(line,"Line 0"))return 7;
    return 0;
}
int main(int argc,char**){
    if(argc>1)return consoleTest();
    static consoleLog::Queue q;
    HANDLE reader,writer;
    assert(CreatePipe(&reader,&writer,nullptr,4096));
    assert(consoleLog::start(q,writer));
    assert(tmpfile_s(&renderLog)==0);
    string payload(1024,'x');
    thread producer([&]{
        for(int i=0;i<1200;++i)report("%d %s\n",i,payload.c_str());
        reportLine("finished");
    });
    assert(WaitForSingleObject(producer.native_handle(),10000)==WAIT_OBJECT_0);
    producer.join();
    rewind(renderLog);
    char line[2048];
    int lines=0;
    while(fgets(line,sizeof(line),renderLog))++lines;
    assert(lines==1201);
    fclose(renderLog);renderLog=nullptr;
    string seen;
    auto end=GetTickCount64()+5000;
    while(GetTickCount64()<end&&seen.find("finished\r\n")==string::npos){
        DWORD n=0;
        assert(PeekNamedPipe(reader,nullptr,0,nullptr,&n,nullptr));
        if(!n){Sleep(1);continue;}
        assert(ReadFile(reader,line,sizeof(line),&n,nullptr));
        seen.append(line,n);
    }
    assert(seen.find("Skipped ")!=string::npos&&seen.find("finished\r\n")!=string::npos);
    puts("Blocked writer, complete file log and console catch-up passed.");
    char exe[MAX_PATH];GetModuleFileNameA(nullptr,exe,MAX_PATH);
    STARTUPINFOA si{sizeof(si)};si.dwFlags=STARTF_USESHOWWINDOW;si.wShowWindow=SW_HIDE;
    PROCESS_INFORMATION pi{};
    char cmd[]="console.exe child";
    assert(CreateProcessA(exe,cmd,nullptr,nullptr,FALSE,CREATE_NEW_CONSOLE,nullptr,nullptr,&si,&pi));
    assert(WaitForSingleObject(pi.hProcess,10000)==WAIT_OBJECT_0);
    DWORD code=0;GetExitCodeProcess(pi.hProcess,&code);
    CloseHandle(pi.hProcess);CloseHandle(pi.hThread);
    printf("Isolated console selection mode and scrollback test exit %lu\n",code);
    return code;
}
