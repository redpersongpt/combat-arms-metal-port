// engine/sys/mac/dataroot_mac.mm - the writable data root of the native client (decision K6,
// native/PLAN_1TO1.md 2.7, WP-DATA). Strong definition of ltmac_PrepareDataRoot (ltmac_hooks.h).
//
// The Windows client runs in its install directory and writes next to its data (Profiles,
// Game\Etc, Log, ...). The app bundle is read-only and signed, so the native client runs in a
// data root instead, where every original relative path keeps working without touching game code:
//
//   ~/Library/Application Support/Combat Arms/      (or $CA_DATA_ROOT)
//     Engine.REZ, ... -> <bundle>/Contents/Resources/Client/...     symbolic links (read-only data)
//     Game/                                                          real directory
//       *.rez, BGM, MOVIES, ... -> <bundle>/.../Client/Game/...      symbolic links
//       Etc/                                                         writable (C_P.txt, CartList.txt,
//                                                                    <nick>_BlackList.txt, ...)
//     Profiles/                                                      writable (player.txt, *_Default.prf)
//     Log/, Jukebox/, Screenshots/                                   writable
//     Connect.cfg, CombatArms.cfg, autoexec.cfg                      writable copies
//
// Every launch: the links are re-created against the bundle's realpath (so moving the app or
// App Translocation never leaves stale links; links of entries the bundle no longer has are
// removed), the writable directories are created, Game/Etc and Profiles files the user does not
// have yet are copied from the bundle, Profiles/*_Default.prf are refreshed when the bundle's copy
// differs (the game only reads them), and the three .cfg files are copied only when missing.
// Existing real files are never overwritten: the user's copy wins over a link.
// First launch only (no Profiles/player.txt yet; the bundle ships none, so CProfileMgr::Init creates
// it from the *_Default.prf matching the hardware, as the Windows client does on a new install):
// profiles and Game/Etc user files are imported from the Wine-based Combat Arms app
// (~/Library/Application Support/CombatArms/prefix/drive_c/CombatArms) - same files, same
// Blowfish/TwoFish keys, so they are used as they are. Files already present are never replaced.
//
// The data root path must stay below 180 characters: the game appends relative names to the
// current directory in MAX_PATH (260) buffers. The physical path counts (getcwd resolves symbolic
// links); a longer root is replaced by the per-user /Users/Shared/Combat Arms-<uid> (mode 0700;
// /Users/Shared is world-writable and sticky, so every macOS user can create theirs).
// A relative $CA_DATA_ROOT is made absolute against the current directory: the launcher hands the
// root on as CA_GAME_DIR after it has entered it, and the client enters CA_GAME_DIR again.
//
// ltmac_PrepareDataRoot(argc, argv) returns the directory the host chdirs to before dsi_Init:
//   1. $CA_GAME_DIR set (development runs, tests on an APFS clone, the package launcher, which has
//      prepared the data root already): returned unchanged, nothing is touched;
//   2. running from a bundle with game data (Contents/Resources/Client/Engine.REZ): the data root,
//      prepared as above (NULL if it cannot be created);
//   3. otherwise (development build outside a bundle): NULL, the host keeps its own default.
// $CA_BUNDLE_DATA names the bundle's data directory explicitly (tests, the launcher), $CA_DATA_ROOT
// the data root, $CA_IMPORT_DIR the install to import from on the first launch ("" = none),
// $CA_SHARED_DIR the directory of the long-path fallback instead of /Users/Shared (tests).
//
// This file is also compiled into the bundle launcher (native/package/launcher.mm).

#import <Foundation/Foundation.h>

#include "ltmac_hooks.h"

#include <errno.h>
#include <limits.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>
#include <unistd.h>

#include <string>
#include <vector>

#define LTMAC_DATAROOT_MAX_PATH 180

namespace {

const char *const kWritableTop[] = { "Profiles", "Log", "Jukebox", "Screenshots" };
const char *const kSeedOnceTop[] = { "Connect.cfg", "CombatArms.cfg", "autoexec.cfg" };

void Log(const char *fmt, ...) __attribute__((format(printf, 1, 2)));
void Log(const char *fmt, ...)
{
	va_list ap;
	va_start(ap, fmt);
	fputs("[dataroot] ", stderr);
	vfprintf(stderr, fmt, ap);
	fputc('\n', stderr);
	va_end(ap);
}

bool IsOneOf(const char *name, const char *const *list, size_t n)
{
	for (size_t i = 0; i < n; ++i)
		if (!strcasecmp(name, list[i]))
			return true;
	return false;
}

bool LStat(const std::string &p, struct stat &st) { return lstat(p.c_str(), &st) == 0; }

bool IsDir(const std::string &p)
{
	struct stat st;
	return stat(p.c_str(), &st) == 0 && S_ISDIR(st.st_mode);
}

bool IsFile(const std::string &p)
{
	struct stat st;
	return stat(p.c_str(), &st) == 0 && S_ISREG(st.st_mode);
}

std::vector<std::string> ListDir(const std::string &dir)
{
	std::vector<std::string> names;
	NSArray<NSString *> *items = [[NSFileManager defaultManager] contentsOfDirectoryAtPath:@(dir.c_str()) error:nil];
	for (NSString *s in items)
	{
		const char *n = s.fileSystemRepresentation;
		if (n[0] == '.' || !strcmp(n, "Icon\r"))   // .DS_Store, ._*, Finder icons
			continue;
		names.push_back(n);
	}
	return names;
}

// Real directory at p (a symbolic link in its place is replaced; a file is an error).
bool EnsureDir(const std::string &p)
{
	struct stat st;
	if (LStat(p, st))
	{
		if (S_ISDIR(st.st_mode))
			return true;
		if (S_ISLNK(st.st_mode))
		{
			unlink(p.c_str());
		}
		else
		{
			Log("%s exists and is not a directory", p.c_str());
			return false;
		}
	}
	if (mkdir(p.c_str(), 0755) != 0 && errno != EEXIST)
	{
		Log("can't create %s: %s", p.c_str(), strerror(errno));
		return false;
	}
	return true;
}

// Symbolic link dst -> target, refreshed when it points elsewhere; a real file or directory at dst
// (the user's own copy) is left alone.
void EnsureLink(const std::string &dst, const std::string &target)
{
	struct stat st;
	if (LStat(dst, st))
	{
		if (!S_ISLNK(st.st_mode))
			return;
		char cur[PATH_MAX];
		ssize_t n = readlink(dst.c_str(), cur, sizeof(cur) - 1);
		if (n >= 0)
		{
			cur[n] = 0;
			if (target == cur)
				return;
		}
		unlink(dst.c_str());
	}
	if (symlink(target.c_str(), dst.c_str()) != 0)
		Log("can't link %s -> %s: %s", dst.c_str(), target.c_str(), strerror(errno));
}

bool SameContents(const std::string &a, const std::string &b)
{
	NSData *da = [NSData dataWithContentsOfFile:@(a.c_str())];
	NSData *db = [NSData dataWithContentsOfFile:@(b.c_str())];
	return da && db && [da isEqualToData:db];
}

// Copy (APFS clone when possible) src -> dst; dst is replaced only when bReplace.
void CopyFile(const std::string &src, const std::string &dst, bool bReplace)
{
	struct stat st;
	if (LStat(dst, st))
	{
		if (!bReplace)
			return;
		unlink(dst.c_str());
	}
	NSError *err = nil;
	if (![[NSFileManager defaultManager] copyItemAtPath:@(src.c_str()) toPath:@(dst.c_str()) error:&err])
	{
		Log("can't copy %s -> %s: %s", src.c_str(), dst.c_str(), err.localizedDescription.UTF8String);
		return;
	}
	chmod(dst.c_str(), 0644);   // the bundle's copies may be read-only
}

// Files of srcDir (no subdirectories) that dstDir does not have yet (case-insensitively, like the
// game will look them up) are copied.
void SeedMissingFiles(const std::string &srcDir, const std::string &dstDir)
{
	std::vector<std::string> have = ListDir(dstDir);
	for (const std::string &name : ListDir(srcDir))
	{
		if (!IsFile(srcDir + "/" + name))
			continue;
		bool found = false;
		for (const std::string &h : have)
			found = found || !strcasecmp(h.c_str(), name.c_str());
		if (!found)
			CopyFile(srcDir + "/" + name, dstDir + "/" + name, false);
	}
}

// Links in dir that point into a game data directory of a bundle (".../Contents/Resources/Client/")
// for names the current bundle (bundleDir) does not have any more, and dangling links, are removed.
void RemoveStaleLinks(const std::string &dir, const std::string &bundleDir)
{
	for (const std::string &name : ListDir(dir))
	{
		std::string p = dir + "/" + name;
		struct stat st;
		if (!LStat(p, st) || !S_ISLNK(st.st_mode))
			continue;
		char target[PATH_MAX];
		ssize_t n = readlink(p.c_str(), target, sizeof(target) - 1);
		if (n < 0)
			continue;
		target[n] = 0;
		struct stat tst;
		bool dangling = stat(p.c_str(), &tst) != 0;
		bool ours = strstr(target, "/Contents/Resources/Client/") != NULL;
		bool inBundle = LStat(bundleDir + "/" + name, tst);
		if (dangling || (ours && !inBundle))
			unlink(p.c_str());
	}
}

std::string RealPath(const std::string &p)
{
	char buf[PATH_MAX];
	return realpath(p.c_str(), buf) ? std::string(buf) : std::string();
}

// The bundle's game data directory (realpath), or "" when not running from a bundle with data.
std::string BundleDataDir()
{
	if (const char *p = getenv("CA_BUNDLE_DATA"))
		if (*p)
			return RealPath(p);
	NSBundle *bundle = [NSBundle mainBundle];
	if (!bundle || ![bundle.bundlePath.pathExtension isEqualToString:@"app"])
		return std::string();
	NSString *res = bundle.resourcePath;
	if (!res)
		return std::string();
	std::string dir = RealPath(std::string(res.fileSystemRepresentation) + "/Client");
	if (dir.empty() || !IsFile(dir + "/Engine.REZ"))
		return std::string();
	return dir;
}

std::string HomeDir()
{
	NSString *h = NSHomeDirectory();
	return h ? std::string(h.fileSystemRepresentation) : std::string(getenv("HOME") ? getenv("HOME") : "");
}

// The path with symbolic links resolved as far as it exists (the rest appended as it is): what
// getcwd will report once the host has entered it.
std::string PhysicalPath(const std::string &p)
{
	std::string head = p, tail;
	while (!head.empty())
	{
		std::string real = RealPath(head);
		if (!real.empty())
			return real + tail;
		size_t slash = head.rfind('/');
		if (slash == std::string::npos)
			break;
		tail = head.substr(slash) + tail;
		head.erase(slash);
	}
	return p;
}

// ~/Library/Application Support/Combat Arms, or $CA_DATA_ROOT (made absolute).
std::string DataRootDir()
{
	std::string root;
	if (const char *p = getenv("CA_DATA_ROOT"))
		if (*p)
			root = p;
	if (root.empty())
	{
		NSArray<NSString *> *dirs = NSSearchPathForDirectoriesInDomains(NSApplicationSupportDirectory, NSUserDomainMask, YES);
		std::string support = dirs.count ? std::string(dirs[0].fileSystemRepresentation) : HomeDir() + "/Library/Application Support";
		root = support + "/Combat Arms";
	}
	if (root[0] != '/')
	{
		char cwd[PATH_MAX];
		if (!getcwd(cwd, sizeof(cwd)))
		{
			Log("can't get the current directory for the relative data root %s: %s", root.c_str(), strerror(errno));
			return std::string();
		}
		while (root.compare(0, 2, "./") == 0)
			root.erase(0, 2);
		root = std::string(cwd) + (strcmp(cwd, "/") ? "/" : "") + root;
	}
	while (root.size() > 1 && root.back() == '/')
		root.pop_back();
	return root;
}

// Per-user fallback for a data root of 180 characters or more: <$CA_SHARED_DIR or /Users/Shared>/
// Combat Arms-<uid>, a private directory ("" if it can't be made or is still too long).
std::string FallbackDataRoot()
{
	std::string base = "/Users/Shared";
	if (const char *p = getenv("CA_SHARED_DIR"))
		if (*p)
			base = p;
	char leaf[64];
	snprintf(leaf, sizeof(leaf), "/Combat Arms-%u", (unsigned)getuid());
	const std::string root = base + leaf;
	if (PhysicalPath(root).size() >= LTMAC_DATAROOT_MAX_PATH)
	{
		Log("fallback data root %s is too long as well", root.c_str());
		return std::string();
	}
	struct stat st;
	if (lstat(root.c_str(), &st) == 0)
	{
		if (!S_ISDIR(st.st_mode) || st.st_uid != getuid())
		{
			Log("fallback data root %s exists and is not a directory of this user", root.c_str());
			return std::string();
		}
		return root;
	}
	if (mkdir(root.c_str(), 0700) != 0)
	{
		Log("can't create %s: %s", root.c_str(), strerror(errno));
		return std::string();
	}
	return root;
}

bool MakeDirs(const std::string &p)
{
	NSError *err = nil;
	if ([[NSFileManager defaultManager] createDirectoryAtPath:@(p.c_str()) withIntermediateDirectories:YES attributes:nil error:&err])
		return true;
	Log("can't create %s: %s", p.c_str(), err.localizedDescription.UTF8String);
	return false;
}

// First launch: profiles and Game/Etc user files of the Wine-based app ($CA_IMPORT_DIR names
// another game directory to import from; set but empty: no import).
void ImportFromWine(const std::string &root)
{
	std::string wine = HomeDir() + "/Library/Application Support/CombatArms/prefix/drive_c/CombatArms";
	if (const char *p = getenv("CA_IMPORT_DIR"))
		wine = p;
	if (wine.empty() || !IsDir(wine + "/Profiles"))
		return;
	int n = 0;
	for (const std::string &name : ListDir(wine + "/Profiles"))
	{
		std::string src = wine + "/Profiles/" + name;
		size_t len = name.size();
		if (!IsFile(src) || len < 4 || strcasecmp(name.c_str() + len - 4, ".txt"))   // profiles, not the defaults
			continue;
		std::string dst = root + "/Profiles/" + name;
		struct stat st;
		if (!LStat(dst, st)) { CopyFile(src, dst, false); ++n; }
	}
	// Game/Etc of the Wine install (its Game is usually a link into the old bundle)
	std::string etc = wine + "/Game/Etc";
	if (IsDir(etc))
	{
		for (const std::string &name : ListDir(etc))
		{
			std::string dst = root + "/Game/Etc/" + name;
			struct stat st;
			if (IsFile(etc + "/" + name) && !LStat(dst, st)) { CopyFile(etc + "/" + name, dst, false); ++n; }
		}
	}
	if (n)
		Log("imported %d file(s) from the Wine install %s", n, wine.c_str());
}

bool HasFileNoCase(const std::string &dir, const char *name)
{
	for (const std::string &h : ListDir(dir))
		if (!strcasecmp(h.c_str(), name))
			return true;
	return false;
}

// The bundle's spelling of a top-level name when it has one ("Profiles", "Log", ...).
std::string BundleName(const std::string &bundle, const char *name)
{
	for (const std::string &b : ListDir(bundle))
		if (!strcasecmp(b.c_str(), name))
			return b;
	return name;
}

bool PrepareDataRoot(const std::string &bundle, const std::string &root)
{
	if (!MakeDirs(root))
		return false;
	const std::string profiles = root + "/" + BundleName(bundle, "Profiles");
	const bool bFirstRun = !HasFileNoCase(profiles, "player.txt");
	if (bFirstRun)
	{
		// before seeding from the bundle: the user's own profile wins over the shipped one
		if (!EnsureDir(profiles) || !EnsureDir(root + "/Game") || !EnsureDir(root + "/Game/Etc"))
			return false;
		ImportFromWine(root);
	}

	for (const std::string &name : ListDir(bundle))
	{
		const std::string src = bundle + "/" + name, dst = root + "/" + name;
		if (IsOneOf(name.c_str(), kWritableTop, sizeof(kWritableTop) / sizeof(kWritableTop[0])))
			continue;   // below
		if (IsOneOf(name.c_str(), kSeedOnceTop, sizeof(kSeedOnceTop) / sizeof(kSeedOnceTop[0])))
		{
			CopyFile(src, dst, false);
			continue;
		}
		if (!strcasecmp(name.c_str(), "Game") && IsDir(src))
		{
			if (!EnsureDir(dst))
				return false;
			for (const std::string &g : ListDir(src))
			{
				if (!strcasecmp(g.c_str(), "Etc") && IsDir(src + "/" + g))
				{
					if (!EnsureDir(dst + "/" + g))
						return false;
					SeedMissingFiles(src + "/" + g, dst + "/" + g);
				}
				else
				{
					EnsureLink(dst + "/" + g, src + "/" + g);
				}
			}
			if (!HasFileNoCase(dst, "Etc") && !EnsureDir(dst + "/Etc"))
				return false;
			RemoveStaleLinks(dst, src);
			continue;
		}
		EnsureLink(dst, src);
	}
	if (!IsDir(root + "/Game") && !EnsureDir(root + "/Game"))
		return false;
	if (!HasFileNoCase(root + "/Game", "Etc") && !EnsureDir(root + "/Game/Etc"))
		return false;

	for (const char *w : kWritableTop)
	{
		const std::string name = BundleName(bundle, w);
		if (!HasFileNoCase(root, name.c_str()) && !EnsureDir(root + "/" + name))
			return false;
		if (!strcasecmp(w, "Profiles") && IsDir(bundle + "/" + name))
		{
			SeedMissingFiles(bundle + "/" + name, root + "/" + name);
			for (const std::string &f : ListDir(bundle + "/" + name))
			{
				size_t len = f.size();
				if (len > 12 && !strcasecmp(f.c_str() + len - 12, "_Default.prf"))
				{
					std::string src = bundle + "/" + name + "/" + f, dst = root + "/" + name + "/" + f;
					struct stat st;
					if (LStat(dst, st) && S_ISREG(st.st_mode) && !SameContents(src, dst))
						CopyFile(src, dst, true);
				}
			}
		}
	}
	// Connect.cfg: the native client always plays its rooms alone (local server)
	if (!IsFile(root + "/Connect.cfg"))
	{
		FILE *f = fopen((root + "/Connect.cfg").c_str(), "wb");
		if (f)
		{
			fputs("[WaitingRoomSetup]\r\nPlayAlone = 1\r\n", f);
			fclose(f);
		}
	}
	RemoveStaleLinks(root, bundle);
	return true;
}

} // namespace

const char *ltmac_PrepareDataRoot(int argc, char **argv)
{
	(void)argc;
	(void)argv;
	if (const char *p = getenv("CA_GAME_DIR"))
		if (*p)
			return p;

	static std::string s_root;
	@autoreleasepool
	{
		const std::string bundle = BundleDataDir();
		if (bundle.empty())
			return NULL;
		std::string root = DataRootDir();
		if (root.empty())
			return NULL;
		const size_t len = PhysicalPath(root).size();
		if (len >= LTMAC_DATAROOT_MAX_PATH)
		{
			std::string alt = FallbackDataRoot();
			Log("data root %s is %zu characters long (limit %d), using %s", root.c_str(), len, LTMAC_DATAROOT_MAX_PATH,
			    alt.empty() ? "none" : alt.c_str());
			if (alt.empty())
				return NULL;
			root = alt;
		}
		if (!PrepareDataRoot(bundle, root))
		{
			Log("data root %s could not be prepared (bundle data %s)", root.c_str(), bundle.c_str());
			return NULL;
		}
		s_root = root;
	}
	return s_root.c_str();
}
