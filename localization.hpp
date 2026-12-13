#pragma once
#include <windows.h>
#include <filesystem>
#include <fstream>
#include <map>
#include <string>
#include <string_view>

namespace advanced
{
    namespace fs = std::filesystem;
    struct Translations
    {
        std::map<std::wstring,std::wstring,std::less<>> entries;
        std::wstring language;

        static std::wstring resolve(std::wstring tag)
        {
            for (auto& c:tag)
                if (c==L'_') c=L'-';
                else if (c>=L'A' && c<=L'Z') c+=32;
            const auto base=tag.substr(0,tag.find(L'-'));
            if (base==L"zh")
            {
                if (tag.starts_with(L"zh-hans")) return L"zh-Hans";
                return tag.starts_with(L"zh-hant") || tag==L"zh-tw" || tag==L"zh-hk" || tag==L"zh-mo"
                    ? L"zh-Hant" : L"zh-Hans";
            }
            if (base==L"pt") return L"pt-BR";
            for (auto code:{L"ja",L"ko",L"ru",L"de",L"es",L"fr",L"it"})
                if (base==code) return base;
            return L"en";
        }

        void load(const fs::path& folder,const std::wstring& tag)
        {
            const auto code=resolve(tag);
            if (code==language) return;
            std::ifstream input(folder/(code+L".ini"),std::ios::binary);
            entries.clear();
            language=code;
            std::string line;
            while (std::getline(input,line))
            {
                if (line.starts_with("\xef\xbb\xbf")) line.erase(0,3);
                if (!line.empty() && line.back()=='\r') line.pop_back();
                if (line.empty() || line[0]=='[' || line[0]==';' || line[0]=='#' ||
                    line.size()>512 || line.find('\0')!=line.npos) continue;
                wchar_t buf[256]{};
                const int n=MultiByteToWideChar(CP_UTF8,MB_ERR_INVALID_CHARS,line.c_str(),-1,buf,256);
                if (!n) continue;
                std::wstring_view row(buf,n-1);
                const auto eq=row.find(L'=');
                if (!eq || eq==row.npos) continue;
                const auto key=row.substr(0,eq),value=row.substr(eq+1);
                if (value.empty() || value.size()>55 ||
                    (key.ends_with(L"{0}") && value.find(L"{0}")==value.npos)) continue;
                entries.emplace(key,value);
            }
        }

        const wchar_t* get(const wchar_t* key) const
        {
            const auto it=entries.find(key);
            return it==entries.end() ? key : it->second.c_str();
        }

        // Treat user translations as text, never as printf format strings.
        std::wstring number(const wchar_t* key,std::wstring_view digits) const
        {
            std::wstring out=get(key);
            auto i=out.find(L"{0}");
            if (i!=out.npos) out.replace(i,3,digits);
            return out;
        }

        std::wstring part(const wchar_t* label) const
        {
            const std::wstring_view text(label);
            for (auto key:{L"Face {0}",L"Hairstyle {0}",L"NPC Hair {0}",L"NPC Face {0}"})
            {
                const auto len=std::wcslen(key)-3;
                if (text.starts_with(std::wstring_view(key,len)))
                    return number(key,text.substr(len));
            }
            return get(label);
        }
    };
}
