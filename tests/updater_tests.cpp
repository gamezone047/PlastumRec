#include <windows.h>
#include <shellapi.h>
#include <iostream>
#include "../src/updater.hpp"
void require(bool ok,const char* message) { if(!ok) throw std::runtime_error(message); }
template<class F> void rejects(F f) { bool threw=false; try {f();} catch(...) {threw=true;} require(threw,"Invalid metadata accepted"); }
std::vector<uint8_t> jsonBytes(const nlohmann::json& j) { auto s=j.dump(); return {s.begin(),s.end()}; }
int main(int argc,char** argv) {
    try {
        if(argc>2 && std::string(argv[1])=="--local-install") {
            auto target=updater::executable(); auto stage=updater::staged(target);
            std::filesystem::copy_file(argv[2],stage);
            std::ifstream in(stage,std::ios::binary); std::vector<uint8_t> bytes((std::istreambuf_iterator<char>(in)),{});
            updater::Result result{stage,"v1.1.0","sha256:"+updater::sha256(bytes),"Local installation test"};
            require(updater::beginInstall(result,target),"Installer handshake failed"); return 0;
        }
        if(argc>1 && std::string(argv[1])=="--live-install") {
            auto result=updater::check(updater::executable(),"0.0.0");
            std::cout<<result.message<<std::endl;
            require(!result.path.empty(),"Live download failed");
            require(updater::beginInstall(result,updater::executable()),"Installer handshake failed");
            return 0;
        }
        require(updater::version("v1.10.0")>updater::version("1.9.9"),"Numeric version comparison");
        for(const auto& v:{"1.2","1.2.3.4","1.2.-1","1.2.3-beta","garbage","1..3"}) rejects([&]{updater::version(v);});
        require(updater::sha256({'a','b','c'})=="ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad","SHA256 test vector");
        nlohmann::json j={{"draft",false},{"prerelease",false},{"tag_name","v1.2.0"},{"assets",nlohmann::json::array({{{"name","PlastumRec.exe"},{"size",100000},{"digest","sha256:"+std::string(64,'a')},{"browser_download_url","https://github.com/gamezone047/PlastumRec/releases/download/v1.2.0/PlastumRec.exe"}}})}};
        require(updater::parseRelease(jsonBytes(j),"1.1.0").tag=="v1.2.0","Valid update missing");
        require(updater::parseRelease(jsonBytes(j),"1.2.0").tag.empty(),"Same version updates");
        j["draft"]=true; require(updater::parseRelease(jsonBytes(j),"1.1.0").tag.empty(),"Draft accepted"); j["draft"]=false;
        j["prerelease"]=true; require(updater::parseRelease(jsonBytes(j),"1.1.0").tag.empty(),"Prerelease accepted"); j["prerelease"]=false;
        auto valid=j;
        j["assets"][0]["browser_download_url"]="https://evil.example/PlastumRec.exe"; rejects([&]{updater::parseRelease(jsonBytes(j),"1.1.0");});
        j=valid; j["assets"][0]["digest"]=nullptr; rejects([&]{updater::parseRelease(jsonBytes(j),"1.1.0");});
        j=valid; j["assets"][0]["size"]=100000000; rejects([&]{updater::parseRelease(jsonBytes(j),"1.1.0");});
        rejects([]{updater::validateImage(std::vector<uint8_t>(1000));});
        std::cout<<"Updater metadata, version, SHA256 and invalid-image checks passed\n"; return 0;
    } catch(const std::exception& e) {std::cerr<<e.what()<<std::endl;return 1;}
}
