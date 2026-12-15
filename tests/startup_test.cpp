#include "Startup.h"
#include <iostream>

#define CHECK(x) do { if(!(x)){std::cerr<<"Failed at "<<__LINE__<<": "<<#x<<'\n';return 1;} } while(false)

namespace {
// No test touches the user's Run key or launches an executable.
struct MemoryEntry {
    std::wstring line;
    bool readable=true,writable=true,ignoreChanges=false;
    unsigned writes=0,deletions=0;
    bool read(std::wstring& out)const{
        if(!readable)return false;
        out=line;
        return true;
    }
    bool write(const std::wstring& command){
        ++writes;
        if(writable&&!ignoreChanges)line=command;
        return writable;
    }
    bool erase(){
        ++deletions;
        if(writable&&!ignoreChanges)line.clear();
        return writable;
    }
};
}

int main(){
    using namespace dock::startup::detail;
    constexpr auto app=LR"(D:\办公 软件\LumaTiles.exe)";
    constexpr auto moved=LR"(C:\Program Files\LumaTiles\LumaTiles.exe)";
    MemoryEntry run;
    CHECK(!enabled(run,app)&&change(run,app,false)&&!run.deletions);
    CHECK(change(run,app,true)&&enabled(run,app));
    CHECK(run.line==LR"("D:\办公 软件\LumaTiles.exe" --startup)");
    CHECK(enabled(run,LR"(d:\办公 软件\lumatiles.EXE)"));
    CHECK(change(run,app,true)&&run.writes==1);
    CHECK(!enabled(run,moved)&&!change(run,moved,false)&&run.deletions==0);
    CHECK(change(run,moved,true)&&enabled(run,moved)&&!enabled(run,app)&&run.writes==2);
    CHECK(!change(run,app,false)&&run.deletions==0);
    CHECK(change(run,moved,false)&&run.deletions==1&&run.line.empty());
    CHECK(change(run,LR"(\\server\tools\LumaTiles.exe)",true));
    CHECK(enabled(run,LR"(\\server\tools\LumaTiles.exe)"));

    for(auto unrelated:{
        LR"("D:\办公 软件\Other.exe" --startup)",
        LR"(D:\办公 软件\LumaTiles.exe --startup)",
        LR"("D:\办公 软件\LumaTiles.exe")",
        LR"("D:\办公 软件\LumaTiles.exe" --startup --settings)",
        LR"("D:\Other.exe" "D:\办公 软件\LumaTiles.exe" --startup)",
        LR"("D:\LumaTiles.exe" --other)",
        LR"("..\LumaTiles.exe" --startup)"}){
        MemoryEntry foreign{unrelated};
        CHECK(!enabled(foreign,app));
        CHECK(!change(foreign,app,true)&&!change(foreign,app,false));
        CHECK(foreign.line==unrelated&&!foreign.deletions&&!foreign.writes);
    }
    MemoryEntry error;
    error.readable=false;
    CHECK(!change(error,app,true)&&!change(error,app,false)&&!error.writes&&!error.deletions);
    error.readable=true;error.writable=false;
    CHECK(!change(error,app,true)&&error.line.empty());
    error.writable=true;error.ignoreChanges=true;
    CHECK(!change(error,app,true)); // Verify the result after a successful API call.
    error.ignoreChanges=false;
    CHECK(change(error,app,true));
    error.ignoreChanges=true;
    CHECK(!change(error,app,false)&&enabled(error,app));

    MemoryEntry lengths;
    CHECK(!change(lengths,L"LumaTiles.exe",true));
    CHECK(!change(lengths,LR"(C:\Other.exe)",true));
    CHECK(!change(lengths,LR"(C:\bad"name\LumaTiles.exe)",true));
    std::wstring longest=LR"(C:\x\LumaTiles.exe)";
    longest.insert(3,commandLimit-tail.size()-1-longest.size(),L'x');
    CHECK(change(lengths,longest,true)&&lengths.line.size()==commandLimit);
    longest.insert(3,1,L'x');
    CHECK(!change(lengths,longest,true)&&lengths.writes==1);
    return 0;
}
