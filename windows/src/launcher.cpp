#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <winsock2.h>
#include <windows.h>
#include <filesystem>
#include <fstream>
#include <string>
#include <vector>
#include <stdexcept>
namespace fs=std::filesystem;
struct Handle { HANDLE h=nullptr; ~Handle(){if(h && h!=INVALID_HANDLE_VALUE)CloseHandle(h);} };
static std::wstring quote(const fs::path& p){return L"\""+p.wstring()+L"\"";}
static void fail(const char* what){throw std::runtime_error(std::string(what)+" (Windows error "+std::to_string(GetLastError())+")");}
static bool available(unsigned short port){SOCKET s=socket(AF_INET,SOCK_STREAM,IPPROTO_TCP);if(s==INVALID_SOCKET)return false;
 BOOL exclusive=TRUE;setsockopt(s,SOL_SOCKET,SO_EXCLUSIVEADDRUSE,(const char*)&exclusive,sizeof(exclusive));
 sockaddr_in a{};a.sin_family=AF_INET;a.sin_addr.s_addr=htonl(INADDR_LOOPBACK);a.sin_port=htons(port);
 bool ok=bind(s,(sockaddr*)&a,sizeof(a))==0;closesocket(s);return ok;}
static PROCESS_INFORMATION start(const fs::path& exe,std::wstring args,const fs::path& cwd,HANDLE job){
 STARTUPINFOW si{};si.cb=sizeof(si);PROCESS_INFORMATION pi{};std::wstring command=quote(exe)+L" "+args;
 if(!CreateProcessW(exe.c_str(),command.data(),nullptr,nullptr,FALSE,CREATE_SUSPENDED|CREATE_NO_WINDOW,nullptr,cwd.c_str(),&si,&pi))fail("Could not start program");
 if(!AssignProcessToJobObject(job,pi.hProcess)){TerminateProcess(pi.hProcess,1);CloseHandle(pi.hThread);CloseHandle(pi.hProcess);fail("Could not manage game process");}
 ResumeThread(pi.hThread);CloseHandle(pi.hThread);return pi;
}
int WINAPI wWinMain(HINSTANCE,HINSTANCE,PWSTR,int){
 try{
  std::vector<wchar_t> path(32768);DWORD n=GetModuleFileNameW(nullptr,path.data(),(DWORD)path.size());if(!n || n==path.size())fail("Could not locate game folder");
  fs::path root=fs::path(std::wstring(path.data(),n)).parent_path(),client=root/L"Client";
  if(!fs::exists(client/L"Engine.exe")||!fs::exists(client/L"Game/CShell.dll")||!fs::exists(root/L"Server/cae-lobby.exe"))throw std::runtime_error("Extract the entire ZIP before running CombatArms.exe.");
  WSADATA wsa{};if(WSAStartup(MAKEWORD(2,2),&wsa))fail("Winsock initialization failed");
  bool ports=available(10002)&&available(27016);WSACleanup();if(!ports)throw std::runtime_error("Another game/server uses port 10002 or 27016. Close it before starting this copy.");
  fs::create_directories(root/L"Saves");
  {std::ofstream cfg(client/L"CombatArms.cfg",std::ios::binary|std::ios::trunc);cfg<<"[Connection]\r\nAuthIP=127.0.0.1\r\nAuthPort=10002\r\n";if(!cfg)throw std::runtime_error("Game folder is not writable. Extract it to a folder you own.");}
  Handle job;job.h=CreateJobObjectW(nullptr,nullptr);if(!job.h)fail("Could not create process group");
  JOBOBJECT_EXTENDED_LIMIT_INFORMATION limits{};limits.BasicLimitInformation.LimitFlags=JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE;
  if(!SetInformationJobObject(job.h,JobObjectExtendedLimitInformation,&limits,sizeof(limits)))fail("Could not set process group limits");
  // Use a fixed working directory and relative ASCII arguments so saves stay inside this copy.
  auto log=root/L"Saves/lobby.log";std::error_code ec;fs::remove(log,ec);
  Handle server;server.h=start(root/L"Server/cae-lobby.exe",L"--data Server/data --state Saves/state.json --config Saves/lobby.ini --log Saves/lobby.log",root,job.h).hProcess;
  bool ready=false;
  for(int i=0;i<300;++i){if(WaitForSingleObject(server.h,0)!=WAIT_TIMEOUT)throw std::runtime_error("Local server failed. See Saves/lobby.log.");std::ifstream f(log);std::string line;while(std::getline(f,line))if(line.find("Waiting for connection (")!=std::string::npos)ready=true;if(ready)break;Sleep(100);}
  if(!ready)throw std::runtime_error("Local server did not become ready. See Saves/lobby.log.");
  Handle game;game.h=start(client/L"Engine.exe",L"-rez Engine.REZ -rez Game -authip 127.0.0.1 -authport 10002",client,job.h).hProcess;
  WaitForSingleObject(game.h,INFINITE);DWORD code=1;GetExitCodeProcess(game.h,&code);
  if(code!=0)throw std::runtime_error("The game exited with an error. Check Client/Log and Saves/lobby.log.");
  return 0;
 }catch(const std::exception& e){MessageBoxA(nullptr,e.what(),"Combat Arms",MB_OK|MB_ICONERROR);return 1;}
}
