// SPDX-License-Identifier: GPL-3.0-or-later WITH AdditionRef-WZ2100-GPL-3.0-Section-7-1.0-or-later

/*
	This file is part of Warzone 2100.
	Copyright (C) 2026  Warzone 2100 Project (https://github.com/Warzone2100)

	Warzone 2100 is free software: you can redistribute it and/or modify
	it under the terms of the GNU General Public License as published by
	the Free Software Foundation, either version 3 of the License, or
	(at your option) any later version.

	Additional terms under Section 7 of the GNU General Public License
	version 3 apply to this file: version 1.0 of the Warzone 2100
	additional terms, or (at your option) any later version, as published
	by the Warzone 2100 Project. They are provided in COPYING.SECTION7 in
	the top-level directory of the source distribution. This notice must
	be kept intact.

	Warzone 2100 is distributed in the hope that it will be useful,
	but WITHOUT ANY WARRANTY; without even the implied warranty of
	MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE. See the
	GNU General Public License for more details.

	You should have received a copy of the GNU General Public License
	along with Warzone 2100. If not, see <https://www.gnu.org/licenses/>.
*/

/** @file
 *  Files in the PhysFS write directory, by native (UTF-8) path (see nativefiles.h)
 */

#include "nativefiles.h"

#include "lib/framework/frame.h"

#include <physfs.h>

#include <algorithm>
#include <cerrno>
#include <vector>

#if defined(WZ_OS_WIN)
# include <windows.h>
# include <sys/types.h>
# include <sys/stat.h>
# include <direct.h>
# include <fcntl.h>
# include <io.h>
#else
# include <sys/types.h>
# include <sys/stat.h>
# include <fcntl.h>
# include <unistd.h>
# include <sys/statvfs.h>
# include <stdio.h> // renameat2(), renamex_np()
#endif

namespace wzdownloads {

#if defined(WZ_OS_WIN)
static std::wstring toWide(const std::string& utf8)
{
	int len = MultiByteToWideChar(CP_UTF8, 0, utf8.c_str(), -1, NULL, 0);
	if (len <= 0)
	{
		return std::wstring();
	}
	std::vector<wchar_t> buf(len, 0);
	if (MultiByteToWideChar(CP_UTF8, 0, utf8.c_str(), -1, buf.data(), len) == 0)
	{
		return std::wstring();
	}
	return std::wstring(buf.data());
}
#endif

static const char* nativeDirSeparator()
{
#if defined(WZ_OS_WIN)
	return "\\";
#else
	return "/";
#endif
}

static bool isSafePathCharacter(char c)
{
	return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '-' || c == '_' || c == '.';
}

bool isSafeRelativePath(const std::string& path)
{
	if (path.empty())
	{
		return false;
	}
	size_t partStart = 0;
	for (size_t i = 0; i <= path.size(); ++i)
	{
		if (i == path.size() || path[i] == '/')
		{
			if (i == partStart || path[partStart] == '.')
			{
				return false;
			}
			partStart = i + 1;
		}
		else if (!isSafePathCharacter(path[i]))
		{
			return false;
		}
	}
	return true;
}

// Whether `path` exists and is a symbolic link (or, on Windows, another reparse point, ex. a junction)
static bool isLink(const std::string& path)
{
#if defined(WZ_OS_WIN)
	const DWORD attributes = GetFileAttributesW(toWide(path).c_str());
	return attributes != INVALID_FILE_ATTRIBUTES && (attributes & FILE_ATTRIBUTE_REPARSE_POINT) != 0;
#else
	struct stat st;
	return lstat(path.c_str(), &st) == 0 && S_ISLNK(st.st_mode);
#endif
}

// The native path of `relativePath` in the native directory `dir` (see NativeWriteDir)
static optional<std::string> nativePathInDir(const std::string& dir, const std::string& relativePath)
{
	if (dir.empty() || !isSafeRelativePath(relativePath))
	{
		return nullopt;
	}
	std::string path = dir;
	if (path.back() != '/' && path.back() != nativeDirSeparator()[0])
	{
		path += nativeDirSeparator();
	}
	size_t partStart = 0;
	while (true)
	{
		size_t partEnd = relativePath.find('/', partStart);
		if (partEnd == std::string::npos)
		{
			partEnd = relativePath.size();
		}
		path += relativePath.substr(partStart, partEnd - partStart);
		if (isLink(path))
		{
			debug(LOG_ERROR, "Downloads: refusing a path through a link: %s", path.c_str());
			return nullopt;
		}
		if (partEnd == relativePath.size())
		{
			return path;
		}
		path += nativeDirSeparator();
		partStart = partEnd + 1;
	}
}

static FILE* nativeOpenFile(const std::string& path, const char* mode)
{
	std::string fopenMode = mode;
	const bool exclusive = fopenMode.find('x') != std::string::npos;
	fopenMode.erase(std::remove(fopenMode.begin(), fopenMode.end(), 'x'), fopenMode.end());
#if defined(WZ_OS_WIN)
	std::wstring wpath = toWide(path);
	std::wstring wmode = toWide(fopenMode);
	if (wpath.empty() || wmode.empty())
	{
		return nullptr;
	}
	if (!exclusive)
	{
		return _wfopen(wpath.c_str(), wmode.c_str());
	}
	// (not "x" itself, which older C runtimes ignore)
	const int fd = _wopen(wpath.c_str(), _O_CREAT | _O_EXCL | _O_BINARY | ((fopenMode.find('+') != std::string::npos) ? _O_RDWR : _O_WRONLY), _S_IREAD | _S_IWRITE);
	if (fd < 0)
	{
		return nullptr;
	}
	FILE* f = _wfdopen(fd, wmode.c_str());
	if (!f)
	{
		_close(fd);
	}
	return f;
#else
	if (!exclusive)
	{
		return fopen(path.c_str(), fopenMode.c_str());
	}
	// O_EXCL also fails on a link at `path` instead of following it
	const int fd = open(path.c_str(), O_CREAT | O_EXCL | O_CLOEXEC | ((fopenMode.find('+') != std::string::npos) ? O_RDWR : O_WRONLY), 0644);
	if (fd < 0)
	{
		return nullptr;
	}
	FILE* f = fdopen(fd, fopenMode.c_str());
	if (!f)
	{
		close(fd);
	}
	return f;
#endif
}

static optional<uint64_t> nativeFileSize(const std::string& path)
{
#if defined(WZ_OS_WIN)
	struct _stat64 st;
	if (_wstat64(toWide(path).c_str(), &st) != 0 || (st.st_mode & _S_IFREG) == 0)
	{
		return nullopt;
	}
	return static_cast<uint64_t>(st.st_size);
#else
	struct stat st;
	if (stat(path.c_str(), &st) != 0 || !S_ISREG(st.st_mode))
	{
		return nullopt;
	}
	return static_cast<uint64_t>(st.st_size);
#endif
}

static bool nativeRemoveFile(const std::string& path)
{
	if (path.empty())
	{
		return false;
	}
#if defined(WZ_OS_WIN)
	if (_wremove(toWide(path).c_str()) == 0)
	{
		return true;
	}
#else
	if (remove(path.c_str()) == 0)
	{
		return true;
	}
#endif
	return errno == ENOENT;
}

static bool nativeMakeDir(const std::string& path)
{
#if defined(WZ_OS_WIN)
	std::wstring wpath = toWide(path);
	if (_wmkdir(wpath.c_str()) == 0)
	{
		return true;
	}
	struct _stat64 st;
	return errno == EEXIST && _wstat64(wpath.c_str(), &st) == 0 && (st.st_mode & _S_IFDIR) != 0;
#else
	if (mkdir(path.c_str(), 0755) == 0)
	{
		return true;
	}
	struct stat st;
	return errno == EEXIST && stat(path.c_str(), &st) == 0 && S_ISDIR(st.st_mode);
#endif
}

#if !defined(WZ_OS_WIN)
static bool copyFileContents(const std::string& from, const std::string& to)
{
	FILE* in = nativeOpenFile(from, "rb");
	if (!in)
	{
		return false;
	}
	FILE* out = nativeOpenFile(to, "wbx");
	if (!out)
	{
		fclose(in);
		return false;
	}
	std::vector<char> buffer(1024 * 1024);
	bool ok = true;
	size_t got = 0;
	while ((got = fread(buffer.data(), 1, buffer.size(), in)) > 0)
	{
		if (fwrite(buffer.data(), 1, got, out) != got)
		{
			ok = false;
			break;
		}
	}
	ok = ok && !ferror(in);
	fclose(in);
	ok = (fclose(out) == 0) && ok;
	if (!ok)
	{
		nativeRemoveFile(to);
	}
	return ok;
}
#endif

static optional<uint64_t> nativeFreeSpace(const std::string& dirPath)
{
#if defined(WZ_OS_WIN)
	ULARGE_INTEGER available;
	if (!GetDiskFreeSpaceExW(toWide(dirPath).c_str(), &available, nullptr, nullptr))
	{
		return nullopt;
	}
	return static_cast<uint64_t>(available.QuadPart);
#else
	struct statvfs st;
	if (statvfs(dirPath.c_str(), &st) != 0)
	{
		return nullopt;
	}
	return static_cast<uint64_t>(st.f_bavail) * static_cast<uint64_t>(st.f_frsize);
#endif
}

#if !defined(WZ_OS_WIN)
// rename() that fails with EEXIST if `to` exists, checking and renaming in one step.
// Fails with ENOSYS, EINVAL or ENOTSUP where the system or the file system can't.
static int renameNoReplace(const char* from, const char* to)
{
# if defined(HAVE_RENAMEAT2)
	return renameat2(AT_FDCWD, from, AT_FDCWD, to, RENAME_NOREPLACE);
# elif defined(HAVE_RENAMEX_NP)
	return renamex_np(from, to, RENAME_EXCL);
# else
	(void)from;
	(void)to;
	errno = ENOSYS;
	return -1;
# endif
}

static bool isUnsupportedError(int error)
{
	if (error == ENOSYS || error == EINVAL || error == ENOTSUP || error == EPERM || error == EMLINK)
	{
		return true;
	}
# if defined(EOPNOTSUPP) && EOPNOTSUPP != ENOTSUP
	if (error == EOPNOTSUPP)
	{
		return true;
	}
# endif
	return false;
}
#endif

static bool nativeMoveFile(const std::string& from, const std::string& to)
{
	if (from.empty() || to.empty())
	{
		return false;
	}
#if defined(WZ_OS_WIN)
	// (without MOVEFILE_REPLACE_EXISTING an existing `to` is never replaced, and MOVEFILE_COPY_ALLOWED works across volumes)
	return MoveFileExW(toWide(from).c_str(), toWide(to).c_str(), MOVEFILE_COPY_ALLOWED | MOVEFILE_WRITE_THROUGH) != 0;
#else
	if (renameNoReplace(from.c_str(), to.c_str()) == 0)
	{
		return true;
	}
	if (isUnsupportedError(errno))
	{
		// link() also fails if `to` exists
		if (link(from.c_str(), to.c_str()) == 0)
		{
			if (unlink(from.c_str()) != 0)
			{
				debug(LOG_ERROR, "Downloads: couldn't remove %s after linking it to %s", from.c_str(), to.c_str());
			}
			return true;
		}
	}
	// Different file systems, or no hard links: copy to a new file, then remove the source
	if (errno != EXDEV && !isUnsupportedError(errno))
	{
		return false;
	}
	if (!copyFileContents(from, to))
	{
		return false;
	}
	nativeRemoveFile(from);
	return true;
#endif
}

static optional<std::string> nativeReadFile(const std::string& path)
{
	FILE* f = nativeOpenFile(path, "rb");
	if (!f)
	{
		return nullopt;
	}
	std::string contents;
	char buffer[4096];
	size_t got = 0;
	while ((got = fread(buffer, 1, sizeof(buffer), f)) > 0)
	{
		contents.append(buffer, got);
	}
	bool ok = !ferror(f);
	fclose(f);
	if (!ok)
	{
		return nullopt;
	}
	return contents;
}

static bool nativeWriteFileReplacing(const std::string& path, const std::string& contents)
{
	std::string tmpPath = path + ".tmp";
	// (a new file, so never through a link left at tmpPath)
	if (!nativeRemoveFile(tmpPath))
	{
		return false;
	}
	FILE* f = nativeOpenFile(tmpPath, "wbx");
	if (!f)
	{
		return false;
	}
	bool ok = fwrite(contents.data(), 1, contents.size(), f) == contents.size();
	ok = (fclose(f) == 0) && ok;
	if (!ok)
	{
		nativeRemoveFile(tmpPath);
		return false;
	}
#if defined(WZ_OS_WIN)
	return MoveFileExW(toWide(tmpPath).c_str(), toWide(path).c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH) != 0;
#else
	return rename(tmpPath.c_str(), path.c_str()) == 0;
#endif
}

// MARK: - NativeWriteDir

optional<NativeWriteDir> NativeWriteDir::current()
{
	const char* writeDir = PHYSFS_getWriteDir();
	if (!writeDir || !*writeDir)
	{
		return nullopt;
	}
	return NativeWriteDir(writeDir);
}

NativeWriteDir::NativeWriteDir(const std::string& newRoot)
	: root(newRoot)
{
	if (root.back() != '/' && root.back() != nativeDirSeparator()[0])
	{
		root += nativeDirSeparator();
	}
}

optional<std::string> NativeWriteDir::nativePath(const std::string& path) const
{
	return nativePathInDir(root, path);
}

FILE* NativeWriteDir::openFile(const std::string& path, const char* mode) const
{
	auto native = nativePath(path);
	return (native.has_value()) ? nativeOpenFile(native.value(), mode) : nullptr;
}

optional<uint64_t> NativeWriteDir::fileSize(const std::string& path) const
{
	auto native = nativePath(path);
	return (native.has_value()) ? nativeFileSize(native.value()) : nullopt;
}

bool NativeWriteDir::fileExists(const std::string& path) const
{
	return fileSize(path).has_value();
}

bool NativeWriteDir::removeFile(const std::string& path) const
{
	auto native = nativePath(path);
	return native.has_value() && nativeRemoveFile(native.value());
}

bool NativeWriteDir::makeDir(const std::string& path) const
{
	auto native = nativePath(path);
	return native.has_value() && nativeMakeDir(native.value());
}

optional<uint64_t> NativeWriteDir::freeSpace() const
{
	return nativeFreeSpace(root);
}

bool NativeWriteDir::moveFile(const std::string& from, const std::string& to) const
{
	auto nativeFrom = nativePath(from);
	auto nativeTo = nativePath(to);
	return nativeFrom.has_value() && nativeTo.has_value() && nativeMoveFile(nativeFrom.value(), nativeTo.value());
}

optional<std::string> NativeWriteDir::readFile(const std::string& path) const
{
	auto native = nativePath(path);
	return (native.has_value()) ? nativeReadFile(native.value()) : nullopt;
}

bool NativeWriteDir::writeFileReplacing(const std::string& path, const std::string& contents) const
{
	// (".tmp" is checked too)
	auto native = nativePath(path);
	return native.has_value() && nativePath(path + ".tmp").has_value() && nativeWriteFileReplacing(native.value(), contents);
}

} // namespace wzdownloads
