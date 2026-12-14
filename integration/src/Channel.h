#pragma once
#include "Wire.h"
#include <string>
#include <vector>

namespace BridgeLab {
// Only the offline fixture starts/stops the host. No discovery, listening socket,
// client-process access, or inputs controlled by another resource.
class Channel {
    HANDLE h[5]{}, process{};
    DWORD child{};
    Mailbox* slot{};
public:
    Channel() = default;
    Channel(const Channel&) = delete;
    Channel& operator=(const Channel&) = delete;
    DWORD Pid() const { return child; }
    Mailbox& Box() { return *slot; }
    bool Alive() const { return process && WaitForSingleObject(process,0)==WAIT_TIMEOUT; }
    bool Send() { return Alive() && SetEvent(h[1]); }
    bool Returned() { return Alive() && WaitForSingleObject(h[2],0)==WAIT_OBJECT_0; }
    bool Open() {
        if(h[0]) return false;
        SECURITY_ATTRIBUTES sa{sizeof(sa),nullptr,TRUE};
        h[0]=CreateFileMappingW(INVALID_HANDLE_VALUE,&sa,PAGE_READWRITE,0,sizeof(Mailbox),nullptr);
        if(!h[0])return false;
        slot=static_cast<Mailbox*>(MapViewOfFile(h[0],FILE_MAP_WRITE,0,0,sizeof(Mailbox)));
        if(!slot)return false;
        for(unsigned i=1;i<=3;++i) if(!(h[i]=CreateEventW(&sa,FALSE,FALSE,nullptr)))return false;
        HANDLE me=GetCurrentProcess();
        if(!DuplicateHandle(me,me,me,&h[4],SYNCHRONIZE,TRUE,0))return false;
        wchar_t path[MAX_PATH]{};
        auto n=GetModuleFileNameW(nullptr,path,MAX_PATH);
        if(!n || n>=MAX_PATH)return false;
        std::wstring exe(path);
        exe.resize(exe.find_last_of(L'\\')+1);
        exe+=L"NativeCoreHost.exe";
        auto cmd=L"\""+exe+L"\"";
        for(auto x:h)cmd+=L" "+std::to_wstring(reinterpret_cast<uintptr_t>(x));
        STARTUPINFOEXW si{};
        si.StartupInfo.cb=sizeof(si);
        SIZE_T bytes=0;
        InitializeProcThreadAttributeList(nullptr,1,0,&bytes);
        std::vector<unsigned char> buf(bytes);
        si.lpAttributeList=reinterpret_cast<LPPROC_THREAD_ATTRIBUTE_LIST>(buf.data());
        if(!InitializeProcThreadAttributeList(si.lpAttributeList,1,0,&bytes))return false;
        PROCESS_INFORMATION pi{};
        bool ok=UpdateProcThreadAttribute(si.lpAttributeList,0,PROC_THREAD_ATTRIBUTE_HANDLE_LIST,h,sizeof(h),nullptr,nullptr)
            && CreateProcessW(exe.c_str(),cmd.data(),nullptr,nullptr,TRUE,
                  EXTENDED_STARTUPINFO_PRESENT|CREATE_NO_WINDOW,nullptr,nullptr,&si.StartupInfo,&pi);
        DeleteProcThreadAttributeList(si.lpAttributeList);
        for(auto x:h)SetHandleInformation(x,HANDLE_FLAG_INHERIT,0);
        if(!ok)return false;
        CloseHandle(pi.hThread);
        process=pi.hProcess;
        child=pi.dwProcessId;
        HANDLE start[]{process,h[2]};
        return WaitForMultipleObjects(2,start,FALSE,5000)==WAIT_OBJECT_0+1 &&
            slot->output.version==Version && slot->output.pid==child;
    }
    bool Stop() {
        if(!process)return true;
        SetEvent(h[3]);
        DWORD rc=1;
        return WaitForSingleObject(process,5000)==WAIT_OBJECT_0 && GetExitCodeProcess(process,&rc) && rc==0;
    }
    ~Channel() {
        Stop();
        if(slot)UnmapViewOfFile(slot);
        if(process)CloseHandle(process);
        for(auto x:h)if(x)CloseHandle(x);
    }
};
}
