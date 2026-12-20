#pragma once
#include <cstdio>
#include "native_profile_file.h"
#include "CharacterInformation.h"
#include <string>
#include <array>
// Per-account local room customization, loaded once and saved atomically.
namespace NativeBotPreferences {
struct Bot { std::wstring name; bool custom=false; int model=0,face=0,head=-1,goggle=-1,backpack=-1,camo=0; };
struct Settings { std::array<Bot,8> bots; int selected=0; };
inline Settings& Get() {
    static Settings s; static int account=-1;
    const int id = CharInfo::Instance().GetUID();
    if (account != id) {
        account=id; s=Settings();
        char path[128]; snprintf(path,sizeof(path),"Profiles/bots-%d.txt",id);
        FILE* f=fopen(path,"rb");
        if (f) {
            int version=0; fscanf(f,"%d",&version);
            if (version==1) for (Bot& b:s.bots) {
                int custom=0,n=0;
                if(fscanf(f,"%d%d%d%d%d%d%d%d",&custom,&b.model,&b.face,&b.head,&b.goggle,&b.backpack,&b.camo,&n)!=8 || n<0 || n>16) break;
                b.custom=custom==1;
                for(int i=0;i<n;++i){ unsigned c; if(fscanf(f,"%u",&c)!=1) break; if(c>=32 && c<=65535) b.name+=(wchar_t)c; }
            }
            fclose(f);
        }
        for(int i=0;i<8;++i) if(s.bots[i].name.empty()) { wchar_t n[24]; swprintf(n,24,L"Bot %d",i+1); s.bots[i].name=n; }
    }
    return s;
}
inline bool Save() {
    char path[128],tmp[140]; snprintf(path,sizeof(path),"Profiles/bots-%d.txt",(int)CharInfo::Instance().GetUID());
    snprintf(tmp,sizeof(tmp),"%s.tmp",path); FILE* f=fopen(tmp,"wb"); if(!f)return false;
    fprintf(f,"1\n");
    for(const Bot& b:Get().bots){ fprintf(f,"%d %d %d %d %d %d %d %zu",b.custom,b.model,b.face,b.head,b.goggle,b.backpack,b.camo,b.name.size()); for(wchar_t c:b.name)fprintf(f," %u",(unsigned)c); fprintf(f,"\n"); }
    const bool ok=!ferror(f); const bool closed=fclose(f)==0;
    return ok && closed && NativeProfileReplace(tmp,path);
}
}
