#pragma once
#include "version.hpp"
#include <winhttp.h>
#include <bcrypt.h>
#include <array>
#include <future>
#include <fstream>
#include <filesystem>
#include <vector>
#include <stdexcept>
#pragma warning(push,0)
#include "../third_party/json.hpp"
#pragma warning(pop)

namespace updater {
namespace fs=std::filesystem;
inline std::wstring widen(const std::string& s) { return std::wstring(s.begin(),s.end()); }
inline fs::path executable() { wchar_t p[32768]{}; if(!GetModuleFileNameW(nullptr,p,32768)) throw std::runtime_error("Cannot locate executable"); return p; }
inline fs::path staged(const fs::path& target) { return target.wstring()+L".update.exe"; }
inline fs::path backup(const fs::path& target) { return target.wstring()+L".previous.exe"; }
inline fs::path replacement(const fs::path& target) { return target.wstring()+L".replacement.exe"; }
inline std::wstring quote(const std::wstring& s) {
    std::wstring out=L"\""; size_t slashes=0;
    for(wchar_t c:s) { if(c==L'\\') { ++slashes; continue; } out.append(c==L'\"'?slashes*2+1:slashes,L'\\'); out+=c; slashes=0; }
    out.append(slashes*2,L'\\'); return out+L"\"";
}
struct Internet { HINTERNET h=nullptr; explicit Internet(HINTERNET value):h(value) { if(!h) throw std::runtime_error("Cannot open HTTPS connection"); } ~Internet(){WinHttpCloseHandle(h);} Internet(const Internet&)=delete; };
inline std::vector<uint8_t> get(const std::wstring& url,size_t limit) {
    URL_COMPONENTS parts{}; parts.dwStructSize=sizeof(parts); parts.dwHostNameLength=(DWORD)-1; parts.dwUrlPathLength=(DWORD)-1; parts.dwExtraInfoLength=(DWORD)-1;
    if(!WinHttpCrackUrl(url.c_str(),0,0,&parts) || parts.nScheme!=INTERNET_SCHEME_HTTPS) throw std::runtime_error("Update requires HTTPS");
    std::wstring host(parts.lpszHostName,parts.dwHostNameLength),path(parts.lpszUrlPath,parts.dwUrlPathLength);
    if(parts.dwExtraInfoLength) path.append(parts.lpszExtraInfo,parts.dwExtraInfoLength);
    Internet session(WinHttpOpen(L"PlastumRec/" L"1.1",WINHTTP_ACCESS_TYPE_DEFAULT_PROXY,WINHTTP_NO_PROXY_NAME,WINHTTP_NO_PROXY_BYPASS,0));
    WinHttpSetTimeouts(session.h,10000,10000,15000,15000);
    Internet connection(WinHttpConnect(session.h,host.c_str(),parts.nPort,0));
    Internet request(WinHttpOpenRequest(connection.h,L"GET",path.c_str(),nullptr,WINHTTP_NO_REFERER,WINHTTP_DEFAULT_ACCEPT_TYPES,WINHTTP_FLAG_SECURE));
    DWORD policy=WINHTTP_OPTION_REDIRECT_POLICY_DISALLOW_HTTPS_TO_HTTP;
    WinHttpSetOption(request.h,WINHTTP_OPTION_REDIRECT_POLICY,&policy,sizeof(policy));
    const wchar_t* headers=L"Accept: application/vnd.github+json\r\nX-GitHub-Api-Version: 2022-11-28\r\n";
    if(!WinHttpSendRequest(request.h,headers,(DWORD)-1,nullptr,0,0,0) || !WinHttpReceiveResponse(request.h,nullptr)) throw std::runtime_error("Update server unavailable");
    DWORD status=0,size=sizeof(status);
    if(!WinHttpQueryHeaders(request.h,WINHTTP_QUERY_STATUS_CODE|WINHTTP_QUERY_FLAG_NUMBER,nullptr,&status,&size,nullptr) || status!=200) throw std::runtime_error("No published update available, or GitHub request limited");
    std::vector<uint8_t> bytes; uint8_t block[65536]; DWORD read=0; ULONGLONG deadline=GetTickCount64()+120000;
    for(;;) {
        if(GetTickCount64()>deadline) throw std::runtime_error("Update download timed out");
        if(!WinHttpReadData(request.h,block,sizeof(block),&read)) throw std::runtime_error("Update download interrupted");
        if(!read) break;
        if(bytes.size()+read>limit) throw std::runtime_error("Update exceeds download limit");
        bytes.insert(bytes.end(),block,block+read);
    }
    return bytes;
}
inline std::array<unsigned,3> version(std::string s) {
    if(!s.empty() && s[0]=='v') s.erase(0,1);
    std::array<unsigned,3> parts{}; size_t pos=0;
    for(int i=0;i<3;++i) {
        size_t end=s.find('.',pos); if(end==std::string::npos) end=s.size();
        if(end==pos || end-pos>5) throw std::runtime_error("Invalid release version");
        for(size_t j=pos;j<end;++j) { if(s[j]<'0'||s[j]>'9') throw std::runtime_error("Invalid release version"); parts[i]=parts[i]*10+s[j]-'0'; }
        if(i<2 && end==s.size()) throw std::runtime_error("Invalid release version");
        if(i==2 && end!=s.size()) throw std::runtime_error("Invalid release version");
        pos=end+1;
    }
    return parts;
}
inline std::string sha256(const std::vector<uint8_t>& bytes) {
    BCRYPT_ALG_HANDLE alg=nullptr; BCRYPT_HASH_HANDLE hash=nullptr;
    if(BCryptOpenAlgorithmProvider(&alg,BCRYPT_SHA256_ALGORITHM,nullptr,0)<0) throw std::runtime_error("Cannot initialize update verification");
    uint8_t digest[32]; NTSTATUS status=BCryptCreateHash(alg,&hash,nullptr,0,nullptr,0,0);
    if(status>=0) status=BCryptHashData(hash,const_cast<PUCHAR>(bytes.data()),(ULONG)bytes.size(),0);
    if(status>=0) status=BCryptFinishHash(hash,digest,sizeof(digest),0);
    if(hash) BCryptDestroyHash(hash); BCryptCloseAlgorithmProvider(alg,0);
    if(status<0) throw std::runtime_error("Cannot verify update");
    std::string out; const char* hex="0123456789abcdef";
    for(auto byte:digest) { out+=hex[byte>>4]; out+=hex[byte&15]; } return out;
}
struct Release { std::string tag,url,digest; size_t size=0; };
inline Release parseRelease(const std::vector<uint8_t>& bytes,const std::string& current) {
    auto j=nlohmann::json::parse(bytes.begin(),bytes.end());
    if(j.at("draft").get<bool>() || j.at("prerelease").get<bool>()) return {};
    auto tag=j.at("tag_name").get<std::string>();
    if(version(tag)<=version(current)) return {};
    for(const auto& a:j.at("assets")) if(a.at("name")=="PlastumRec.exe") {
        Release r{tag,a.at("browser_download_url").get<std::string>(),a.at("digest").get<std::string>(),a.at("size").get<size_t>()};
        if(r.url!="https://github.com/" PLASTUMREC_REPOSITORY "/releases/download/"+tag+"/PlastumRec.exe") throw std::runtime_error("Unexpected update download location");
        if(r.digest.size()!=71 || r.digest.substr(0,7)!="sha256:" || r.digest.find_first_not_of("0123456789abcdef",7)!=std::string::npos || r.size<65536 || r.size>64*1024*1024) throw std::runtime_error("Release has no valid SHA-256 digest or size");
        return r;
    }
    throw std::runtime_error("Release has no PlastumRec.exe asset");
}
inline void validateImage(const std::vector<uint8_t>& bytes) {
    if(bytes.size()<sizeof(IMAGE_DOS_HEADER)) throw std::runtime_error("Invalid update executable");
    IMAGE_DOS_HEADER dos; memcpy(&dos,bytes.data(),sizeof(dos));
    if(dos.e_magic!=IMAGE_DOS_SIGNATURE || dos.e_lfanew<0 || (size_t)dos.e_lfanew+sizeof(IMAGE_NT_HEADERS64)>bytes.size()) throw std::runtime_error("Invalid update executable");
    IMAGE_NT_HEADERS64 nt; memcpy(&nt,bytes.data()+dos.e_lfanew,sizeof(nt));
    if(nt.Signature!=IMAGE_NT_SIGNATURE || nt.FileHeader.Machine!=IMAGE_FILE_MACHINE_AMD64 || nt.OptionalHeader.Magic!=IMAGE_NT_OPTIONAL_HDR64_MAGIC || nt.OptionalHeader.Subsystem!=IMAGE_SUBSYSTEM_WINDOWS_GUI) throw std::runtime_error("Update is not a Windows x64 app");
}
struct Result { fs::path path; std::string tag,digest,message; };
inline Result check(const fs::path& target,const std::string& current=PLASTUMREC_VERSION) {
    try {
        auto release=parseRelease(get(L"https://api.github.com/repos/"+widen(PLASTUMREC_REPOSITORY)+L"/releases/latest",2*1024*1024),current);
        if(release.tag.empty()) return {{},{},{},"Up to date"};
        auto bytes=get(widen(release.url),64*1024*1024);
        if(bytes.size()!=release.size || "sha256:"+sha256(bytes)!=release.digest) throw std::runtime_error("Update verification failed; keeping current version");
        validateImage(bytes);
        auto path=staged(target);
        // Never overwrite an existing staged file: it may be a live update worker.
        HANDLE file=CreateFileW(path.c_str(),GENERIC_WRITE,0,nullptr,CREATE_NEW,FILE_ATTRIBUTE_NORMAL,nullptr);
        if(file==INVALID_HANDLE_VALUE) throw std::runtime_error("Update staging file exists or app folder is not writable");
        DWORD written=0; bool ok=WriteFile(file,bytes.data(),(DWORD)bytes.size(),&written,nullptr) && written==bytes.size() && FlushFileBuffers(file);
        CloseHandle(file);
        if(!ok) { DeleteFileW(path.c_str()); throw std::runtime_error("Cannot save update in app folder"); }
        return {path,release.tag,release.digest,"Update downloaded; waiting for idle recorder"};
    } catch(const std::exception& e) { return {{},{},{},e.what()}; }
}
inline bool spawn(const fs::path& path,const std::wstring& arguments) {
    std::wstring cmd=quote(path.wstring())+L" "+arguments;
    STARTUPINFOW si{}; si.cb=sizeof(si); PROCESS_INFORMATION pi{};
    if(!CreateProcessW(path.c_str(),cmd.data(),nullptr,nullptr,FALSE,CREATE_NO_WINDOW,nullptr,path.parent_path().c_str(),&si,&pi)) return false;
    CloseHandle(pi.hThread); CloseHandle(pi.hProcess); return true;
}
inline bool beginInstall(const Result& ready,const fs::path& target) {
    std::ifstream in(ready.path,std::ios::binary); std::vector<uint8_t> bytes((std::istreambuf_iterator<char>(in)),{});
    if(bytes.size()>64*1024*1024 || "sha256:"+sha256(bytes)!=ready.digest) throw std::runtime_error("Staged update changed; refusing installation");
    std::wstring eventName=L"Local\\PlastumRec.Update."+std::to_wstring(GetCurrentProcessId());
    HANDLE event=CreateEventW(nullptr,TRUE,FALSE,eventName.c_str()); if(!event) return false;
    bool started=spawn(ready.path,L"--install-update "+std::to_wstring(GetCurrentProcessId())+L" "+quote(target.wstring()));
    bool readyToExit=started && WaitForSingleObject(event,15000)==WAIT_OBJECT_0;
    CloseHandle(event); return readyToExit;
}
inline bool samePath(const fs::path& a,const fs::path& b) { return _wcsicmp(fs::absolute(a).lexically_normal().c_str(),fs::absolute(b).lexically_normal().c_str())==0; }
// Executed before creating the single-instance mutex. The new EXE is also its own installer.
inline bool installerMode() {
    int count=0; auto argv=CommandLineToArgvW(GetCommandLineW(),&count); if(!argv) return false;
    std::vector<std::wstring> args(argv,argv+count); LocalFree(argv);
    if(count!=4 || args[1]!=L"--install-update") return false;
    try {
        fs::path target=args[3];
        if(!target.is_absolute() || !samePath(executable(),staged(target))) throw std::runtime_error("Invalid update target");
        DWORD pid=std::stoul(args[2]); HANDLE parent=OpenProcess(SYNCHRONIZE|PROCESS_QUERY_LIMITED_INFORMATION,FALSE,pid);
        if(!parent) throw std::runtime_error("Recorder exited before updater handshake; restart it to retry");
        wchar_t name[32768]; DWORD length=32768;
        bool matches=QueryFullProcessImageNameW(parent,0,name,&length) && samePath(name,target);
        if(matches) {
            auto eventName=L"Local\\PlastumRec.Update."+std::to_wstring(pid);
            HANDLE event=OpenEventW(EVENT_MODIFY_STATE,FALSE,eventName.c_str());
            if(event) { SetEvent(event); CloseHandle(event); } else matches=false;
        }
        DWORD wait=matches?WaitForSingleObject(parent,120000):WAIT_FAILED; CloseHandle(parent);
        if(wait!=WAIT_OBJECT_0) throw std::runtime_error("Recorder did not close; update deferred");
        if(fs::exists(backup(target))) throw std::runtime_error("Previous update backup still exists; update deferred");
        // Windows locks the running helper image. Copy it to an unmapped file
        // before atomic replacement; never try to replace with the live image.
        if(!CopyFileW(executable().c_str(),replacement(target).c_str(),TRUE)) throw std::runtime_error("Cannot stage replacement; current version retained");
        if(!ReplaceFileW(target.c_str(),replacement(target).c_str(),backup(target).c_str(),0,nullptr,nullptr)) {
            DeleteFileW(replacement(target).c_str());
            throw std::runtime_error("Cannot replace app; current version retained");
        }
        if(!spawn(target,L"--finish-update "+std::to_wstring(GetCurrentProcessId()))) {
            // Roll back if the new version cannot be launched.
            ReplaceFileW(target.c_str(),backup(target).c_str(),nullptr,0,nullptr,nullptr);
            throw std::runtime_error("Cannot restart updated app; restart manually");
        }
    } catch(const std::exception& e) { MessageBoxW(nullptr,widen(e.what()).c_str(),L"PlastumRec update",MB_OK|MB_ICONWARNING); }
    return true;
}
inline void cleanup() {
    // Called at ordinary startup. Only our fixed update sidecars are eligible.
    auto target=executable();
    for(const auto& path:{backup(target),staged(target),replacement(target)}) {
        for(int i=0;i<20 && fs::exists(path);++i) { if(DeleteFileW(path.c_str())) break; Sleep(100); }
    }
}
}
