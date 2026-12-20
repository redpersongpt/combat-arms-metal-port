// util.cpp - see util.h.
#include "util.h"

#include <algorithm>
#include <cctype>
#include <cstdio>
#include <dirent.h>
#include <map>
#include <strings.h>
#include <sys/stat.h>

namespace util {

std::string lower(std::string s) {
    for (auto& c : s) c = (char)std::tolower((unsigned char)c);
    return s;
}

std::string upper(std::string s) {
    for (auto& c : s) c = (char)std::toupper((unsigned char)c);
    return s;
}

std::string basename(const std::string& p) {
    size_t k = p.find_last_of("/\\");
    return k == std::string::npos ? p : p.substr(k + 1);
}

std::string dirname(const std::string& p) {
    size_t k = p.find_last_of("/\\");
    if (k == std::string::npos) return ".";
    if (k == 0) return "/";
    return p.substr(0, k);
}

std::string stem(const std::string& p) {
    std::string b = basename(p);
    size_t k = b.find_last_of('.');
    return k == std::string::npos ? b : b.substr(0, k);
}

std::string join(const std::string& a, const std::string& b) {
    if (a.empty()) return b;
    if (a.back() == '/') return a + b;
    return a + "/" + b;
}

bool isFile(const std::string& p) {
    struct stat st;
    return stat(p.c_str(), &st) == 0 && S_ISREG(st.st_mode);
}

bool isDir(const std::string& p) {
    struct stat st;
    return stat(p.c_str(), &st) == 0 && S_ISDIR(st.st_mode);
}

bool readFile(const std::string& p, std::vector<uint8_t>& out) {
    FILE* f = fopen(p.c_str(), "rb");
    if (!f) return false;
    fseek(f, 0, SEEK_END);
    long n = ftell(f);
    fseek(f, 0, SEEK_SET);
    out.resize(n > 0 ? (size_t)n : 0);
    size_t got = n > 0 ? fread(out.data(), 1, out.size(), f) : 0;
    fclose(f);
    return got == out.size();
}

std::vector<std::string> listDir(const std::string& dir) {
    std::vector<std::string> r;
    DIR* d = opendir(dir.c_str());
    if (!d) return r;
    while (dirent* e = readdir(d)) {
        if (e->d_name[0] == '.') continue;
        r.emplace_back(e->d_name);
    }
    closedir(d);
    std::sort(r.begin(), r.end());
    return r;
}

std::string findFileCI(const std::string& dir, const std::string& name) {
    DIR* d = opendir(dir.c_str());
    if (!d) return "";
    std::string hit;
    while (dirent* e = readdir(d)) {
        if (!strcasecmp(e->d_name, name.c_str())) {
            hit = join(dir, e->d_name);
            break;
        }
    }
    closedir(d);
    return hit;
}

std::string resolveGamePath(const std::string& root, const std::string& rel) {
    std::string cur = root;
    size_t i = 0;
    std::string r = rel;
    std::replace(r.begin(), r.end(), '\\', '/');
    while (i <= r.size()) {
        size_t j = r.find('/', i);
        if (j == std::string::npos) j = r.size();
        std::string comp = r.substr(i, j - i);
        i = j + 1;
        if (comp.empty() || comp == ".") continue;
        std::string next = findFileCI(cur, comp);
        if (next.empty()) return "";
        cur = next;
    }
    return isFile(cur) ? cur : "";
}

std::string findInTree(const std::string& root, const std::string& name) {
    static std::map<std::string, std::map<std::string, std::string>> cache;
    auto it = cache.find(root);
    if (it == cache.end()) {
        std::map<std::string, std::string> idx;
        std::vector<std::string> stack{root};
        while (!stack.empty()) {
            std::string d = stack.back();
            stack.pop_back();
            for (const auto& f : listDir(d)) {
                std::string p = join(d, f);
                if (isDir(p)) stack.push_back(p);
                else idx.emplace(lower(f), p);
            }
        }
        it = cache.emplace(root, std::move(idx)).first;
    }
    auto h = it->second.find(lower(name));
    return h == it->second.end() ? "" : h->second;
}

}  // namespace util
