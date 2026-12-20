// util.h - path helpers (game data uses Windows-style, case-insensitive paths).
#pragma once
#include <cstdint>
#include <string>
#include <vector>

namespace util {

std::string lower(std::string s);
std::string upper(std::string s);
std::string basename(const std::string& p);
std::string dirname(const std::string& p);
std::string stem(const std::string& p);           // basename without extension
std::string join(const std::string& a, const std::string& b);
bool isFile(const std::string& p);
bool isDir(const std::string& p);
bool readFile(const std::string& p, std::vector<uint8_t>& out);

// Case-insensitive lookup of `name` inside directory `dir` ("" if absent).
std::string findFileCI(const std::string& dir, const std::string& name);
// Resolves "GUNS_T_PV_AR\PV_AR_M4A1.dtx" under root, case-insensitively.
std::string resolveGamePath(const std::string& root, const std::string& rel);
// Recursive search by file name (cached index of the tree).
std::string findInTree(const std::string& root, const std::string& name);
// Lists files of a directory (names only).
std::vector<std::string> listDir(const std::string& dir);

}  // namespace util
