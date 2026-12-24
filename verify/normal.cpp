// Developer-only test runner: use only this process's own non-elevated UAC half.
#include <windows.h>
#include <cstdio>
#include <string>
int wmain(int argc,wchar_t** argv){
 if(argc!=2)return 1;
 HANDLE self=nullptr;DWORD n=0;TOKEN_LINKED_TOKEN pair{};TOKEN_ELEVATION el{};
 if(!OpenProcessToken(GetCurrentProcess(),TOKEN_QUERY,&self)||!GetTokenInformation(self,TokenLinkedToken,&pair,sizeof(pair),&n)){printf("No linked context %lu\n",GetLastError());return 2;}
 if(!GetTokenInformation(pair.LinkedToken,TokenElevation,&el,sizeof(el),&n)||el.TokenIsElevated){puts("Not a standard context; stopped");return 3;}
 std::wstring path=argv[1];if(!path.ends_with(L"\\MoTranslate.exe"))return 4;
 STARTUPINFOW si{sizeof(si)};PROCESS_INFORMATION pi{};std::wstring cmd=L"\""+path+L"\"";
 if(!CreateProcessWithTokenW(pair.LinkedToken,0,path.c_str(),cmd.data(),0,nullptr,nullptr,&si,&pi)){printf("launch error %lu\n",GetLastError());return 5;}
 WaitForInputIdle(pi.hProcess,4000);printf("standard launch pid=%lu elevated=%lu\n",pi.dwProcessId,el.TokenIsElevated);
 CloseHandle(pi.hThread);CloseHandle(pi.hProcess);CloseHandle(pair.LinkedToken);CloseHandle(self);
}
