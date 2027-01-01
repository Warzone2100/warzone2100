// SPDX-License-Identifier: GPL-3.0-or-later WITH AdditionRef-WZ2100-GPL-3.0-Section-7-1.0-or-later AND curl

/*
	This file is part of Warzone 2100.
	Copyright (C) 2020-2026  Warzone 2100 Project (https://github.com/Warzone2100)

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

	------

	Portions of this file are derived from cURL examples, which are licensed under the curl license.
	(The terms are also available at https://curl.haxx.se/docs/copyright.html.)

	curl license:
	COPYRIGHT AND PERMISSION NOTICE

	Copyright (c) 1996 - 2020, Daniel Stenberg, daniel@haxx.se, and many
	contributors, see the THANKS file.

	All rights reserved.

	Permission to use, copy, modify, and distribute this software for any purpose
	with or without fee is hereby granted, provided that the above copyright notice
	and this permission notice appear in all copies.

	THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR
	IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY,
	FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT OF THIRD PARTY RIGHTS.
	IN NO EVENT SHALL THE AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM,
	DAMAGES OR OTHER LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE,
	ARISING FROM, OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER
	DEALINGS IN THE SOFTWARE.

	Except as contained in this notice, the name of a copyright holder shall not be
	used in advertising or otherwise to promote the sale, use or other dealings in
	this Software without prior written authorization of the copyright holder.
*/

#if !defined(__EMSCRIPTEN__)

#define NOMINMAX
#include "urlrequest.h"
#include "urlrequest_private.h"
#include "lib/framework/wzapp.h"
#include "lib/framework/waitlog.h"
#include <atomic>
#include <list>
#include <algorithm>
#include <cstdio>
#include <iterator>
#include <vector>
// On Fedora 40, GCC 14 produces false-positive warnings for -Walloc-zero
// when compiling <regex> with optimizations. Silence these warnings.
#if !defined(__clang__) && !defined(__INTEL_COMPILER) && defined(__GNUC__) && __GNUC__ >= 14 && defined(__OPTIMIZE__)
# pragma GCC diagnostic push
# pragma GCC diagnostic ignored "-Walloc-zero"
#endif
# include <regex>
#if !defined(__clang__) && !defined(__INTEL_COMPILER) && defined(__GNUC__) && __GNUC__ >= 14 && defined(__OPTIMIZE__)
# pragma GCC diagnostic pop
#endif
#include <stdlib.h>
#include <chrono>
#include <sstream>
#include <stdexcept>
#include <unordered_map>

#if defined(WZ_OS_UNIX)
# include <fcntl.h>
# ifndef _POSIX_C_SOURCE
#  define _POSIX_C_SOURCE 1
# endif
# ifndef _XOPEN_SOURCE
#  define _XOPEN_SOURCE
# endif
# ifndef _POSIX_SOURCE
#  define _POSIX_SOURCE
# endif
# include <stdio.h>
#endif

#if defined(_MSC_VER) && !defined(__clang__)
// Force-define UTF_CPP_CPLUSPLUS to C++17 for MSVC, because:
// "By default, Visual Studio always returns the value 199711L for the __cplusplus preprocessor macro."
#define UTF_CPP_CPLUSPLUS 201703L
#endif
#include <utfcpp/source/utf8.h>

#undef max
#undef min

#define MAX_WAIT_ON_SHUTDOWN_SECONDS 5

static volatile bool urlRequestQuit = false;

static WZ_THREAD        *urlRequestThread = nullptr;
static WZ_MUTEX         *urlRequestMutex = nullptr;
static WZ_SEMAPHORE     *urlRequestSemaphore = nullptr;

struct AsyncRequestImpl : public AsyncRequest
{
public:
	// **MUST** be accessed while holding the urlRequestMutex
	bool cancelFlag = false;
};

class CURLHTTPResponseDetails : public HTTPResponseDetails {
public:
	CURLHTTPResponseDetails(CURLcode curlResult, long httpStatusCode, optional<std::string> primaryIp, std::shared_ptr<HTTPResponseHeaders> responseHeaders, std::string curlErrorDetails = std::string())
	: HTTPResponseDetails(httpStatusCode, responseHeaders)
	, _curlResult(curlResult)
	, primaryIp(primaryIp)
	, _curlErrorDetails(std::move(curlErrorDetails))
	{ }
	virtual ~CURLHTTPResponseDetails()
	{ }

	CURLcode curlResult() const { return _curlResult; }

	// The detailed error message libcurl wrote to CURLOPT_ERRORBUFFER (may be empty)
	// For TLS failures, this contains the TLS backend's specific error
	const std::string& curlErrorDetails() const { return _curlErrorDetails; }

	optional<std::string> getPrimaryIP() const override
	{
		return primaryIp;
	}

	std::string getInternalResultDescription() const override
	{
		std::string description;
		const char *pStrError = curl_easy_strerror(_curlResult);
		if (pStrError)
		{
			description = pStrError;
		}
		if (!_curlErrorDetails.empty() && _curlErrorDetails != description)
		{
			if (!description.empty())
			{
				description += ": ";
			}
			description += _curlErrorDetails;
		}
		return description;
	}

private:
	CURLcode _curlResult;
	optional<std::string> primaryIp;
	std::string _curlErrorDetails;
};

static bool isCURLTLSError(CURLcode result)
{
	switch (result)
	{
		case CURLE_SSL_CONNECT_ERROR:
		case CURLE_SSL_CERTPROBLEM:
		case CURLE_SSL_CIPHER:
#if LIBCURL_VERSION_NUM >= 0x071101	// cURL 7.17.1+
		case CURLE_PEER_FAILED_VERIFICATION:
#endif
#if LIBCURL_VERSION_NUM < 0x073E00	// cURL < 7.62.0 (afterwards, CURLE_SSL_CACERT is an alias for CURLE_PEER_FAILED_VERIFICATION)
		case CURLE_SSL_CACERT:
#endif
#if LIBCURL_VERSION_NUM >= 0x071000	// cURL 7.16.0+
		case CURLE_SSL_CACERT_BADFILE:
#endif
#if LIBCURL_VERSION_NUM >= 0x071300	// cURL 7.19.0+
		case CURLE_SSL_ISSUER_ERROR:
#endif
#if LIBCURL_VERSION_NUM >= 0x072900	// cURL 7.41.0+
		case CURLE_SSL_INVALIDCERTSTATUS:
#endif
			return true;
		default:
			return false;
	}
}

// Formats a cURL failure for logging, ex: "error 35 (SSL connect error: schannel: ...)"
static std::string describeCURLFailure(const CURLHTTPResponseDetails& details)
{
	return astringf("error %d (%s)", static_cast<int>(details.curlResult()), details.getInternalResultDescription().c_str());
}

// Returns just "scheme://host[:port]" from a URL (omitting any userinfo, path, query, or fragment), for logging
static std::string urlOriginForLogging(const std::string& url)
{
	size_t authorityStart = url.find("://");
	if (authorityStart == std::string::npos)
	{
		return "<unknown>";
	}
	authorityStart += 3;
	size_t authorityEnd = url.find_first_of("/?#", authorityStart);
	std::string authority = url.substr(authorityStart, (authorityEnd == std::string::npos) ? std::string::npos : (authorityEnd - authorityStart));
	size_t userInfoEnd = authority.rfind('@');
	if (userInfoEnd != std::string::npos)
	{
		authority = authority.substr(userInfoEnd + 1);
	}
	return url.substr(0, authorityStart) + authority;
}

// MARK: - Handle thread-safety for cURL

#if defined(USE_OPENSSL_LOCKS_INIT)
# include <openssl/crypto.h>

// lock callbacks are only needed for OpenSSL < 1.1.0
# if OPENSSL_VERSION_NUMBER < 0x10100000L

/* we have this global to let the callback get easy access to it */
static std::vector<WZ_MUTEX *> lockarray;

static void lock_callback(int mode, int type, const char * file, int line)
{
	(void)file;
	(void)line;
	if(mode & CRYPTO_LOCK) {
		wzMutexLock(lockarray[type]);
	}
	else {
		wzMutexUnlock(lockarray[type]);
	}
}

#  if OPENSSL_VERSION_NUMBER >= 0x10000000
// for CRYPTO_THREADID_set_callback API
static void thread_id(CRYPTO_THREADID *id)
{
	CRYPTO_THREADID_set_numeric(id, (unsigned long)wzThreadID(nullptr));
}
#  else
// for old CRYPTO_set_id_callback API
static unsigned long thread_id(void)
{
  unsigned long ret;

  ret = (unsigned long)wzThreadID(nullptr);
  return ret;
}
#  endif

static void init_locks(void)
{
	lockarray.resize(CRYPTO_num_locks());

	for(size_t i = 0; i < lockarray.size(); i++) {
		lockarray[i] = wzMutexCreate();
	}
#  if OPENSSL_VERSION_NUMBER >= 0x10000000
	CRYPTO_THREADID_set_callback(thread_id);
#  else
	CRYPTO_set_id_callback(thread_id);
#  endif
	CRYPTO_set_locking_callback(lock_callback);
}

static void kill_locks(void)
{
	CRYPTO_set_locking_callback(NULL);
	for(size_t i = 0; i < lockarray.size(); i++) {
		wzMutexDestroy(lockarray[i]);
	}

	lockarray.clear();
}
# else // no OpenSSL lock callbacks needed
# define init_locks()
# define kill_locks()
# endif
#elif defined(USE_OLD_GNUTLS_LOCKS_INIT)
# include <gcrypt.h>
# include <errno.h>

GCRY_THREAD_OPTION_PTHREAD_IMPL;

void init_locks(void)
{
  gcry_control(GCRYCTL_SET_THREAD_CBS);
}

# define kill_locks()
#else
# define init_locks()
# define kill_locks()
#endif

struct SemVer
{
	unsigned long maj;
	unsigned long min;
	unsigned long rev;

	SemVer()
	: maj(0)
	, min(0)
	, rev(0)
	{ }

	SemVer(unsigned long maj, unsigned long min, unsigned long rev)
	: maj(maj)
	, min(min)
	, rev(rev)
	{ }

	bool operator <(const SemVer& b) {
		return (maj < b.maj) ||
				((maj == b.maj) && (
					(min < b.min) ||
					((min == b.min) && (rev < b.rev))
				));
	}
	bool operator <=(const SemVer& b) {
		return (maj < b.maj) ||
				((maj == b.maj) && (
					(min < b.min) ||
					((min == b.min) && (rev <= b.rev))
				));
	}
	bool operator >(const SemVer& b) {
		return !(*this <= b);
	}
	bool operator >=(const SemVer& b) {
		return !(*this < b);
	}
};

bool verify_curl_ssl_thread_safe_setup()
{
	// verify SSL backend version (if possible explicit thread-safety locks setup is required)
	const curl_version_info_data * info = curl_version_info(CURLVERSION_NOW);
	std::cmatch cm;

	const char* ssl_version_str = info->ssl_version;

	// GnuTLS
	std::regex gnutls_regex("^GnuTLS\\/([\\d]+)\\.([\\d]+)\\.([\\d]+).*");
	std::regex_match(ssl_version_str, cm, gnutls_regex);
	if(!cm.empty())
	{
		SemVer version;
		try {
			version.maj = std::stoul(cm[1]);
			version.min = std::stoul(cm[2]);
		}
		catch (const std::exception &e) {
			debug(LOG_WARNING, "Failed to convert string to unsigned long because of error: %s", e.what());
		}

		// explicit gcry_control() is required when GnuTLS < 2.11.0
		SemVer min_safe_version = {2, 11, 0};
		if (version >= min_safe_version)
		{
			return true;
		}

		// explicit gcry_control() is required when GnuTLS < 2.11.0
#if defined(USE_OPENSSL_LOCKS_INIT) || !defined(USE_OLD_GNUTLS_LOCKS_INIT)
		// but we didn't initialize it
		return false;
#else
		// and we *did* initialize it
		return true;
#endif
	}

	// OpenSSL, libressl, BoringSSL
	std::regex e("^(OpenSSL|libressl|BoringSSL)\\/([\\d]+)\\.([\\d]+)\\.([\\d]+).*");
	std::regex_match(ssl_version_str, cm, e);
	if(!cm.empty())
	{
		ASSERT(cm.size() == 5, "Unexpected # of match results: %zu", cm.size());
		std::string variant = cm[1];
		SemVer version;
		try {
			version.maj = std::stoul(cm[2]);
			version.min = std::stoul(cm[3]);
		}
		catch (const std::exception &e) {
			debug(LOG_WARNING, "Failed to convert string to unsigned long because of error: %s", e.what());
		}
		if (variant == "OpenSSL")
		{
			// for OpenSSL < 1.1.0, callbacks must be set
			SemVer min_safe_version = {1, 1, 0};
			if (version >= min_safe_version)
			{
				return true;
			}
			// for OpenSSL < 1.1.0, callbacks must be set
#if !defined(USE_OPENSSL_LOCKS_INIT)
			// but we didn't set them
			return false;
#else
			// and we *did* set them
			return true;
#endif
		}
		else
		{
			// TODO: Handle libressl, BoringSSL
		}
	}

	// otherwise, ssl backend should be thread-safe automatically
	return true;
}

// MARK: - Handle progress callbacks

#if LIBCURL_VERSION_NUM >= 0x073d00
/* In libcurl 7.61.0, support was added for extracting the time in plain
   microseconds. Older libcurl versions are stuck in using 'double' for this
   information so we complicate this example a bit by supporting either
   approach. */
#define TIME_IN_US 1
#define TIMETYPE curl_off_t
#define TIMEOPT CURLINFO_TOTAL_TIME_T
#define MINIMAL_PROGRESS_FUNCTIONALITY_INTERVAL     100000	// 100ms (progress callbacks drive UI progress displays)
#else
#define TIMETYPE double
#define TIMEOPT CURLINFO_TOTAL_TIME
#define MINIMAL_PROGRESS_FUNCTIONALITY_INTERVAL     0.1		// 100ms (progress callbacks drive UI progress displays)
#endif

#define STOP_DOWNLOAD_AFTER_THIS_MANY_BYTES         6000
#define MAXIMUM_DOWNLOAD_SIZE                       2147483647L
#define MAXIMUM_IN_MEMORY_DOWNLOAD_SIZE				1 << 29		// 512 MB, default max download limit

class URLTransferRequest;

struct myprogress {
  TIMETYPE lastruntime = (TIMETYPE)0; /* type depends on version, see above */
  URLTransferRequest *request;
};

// MARK: -

static size_t WriteMemoryCallback_URLTransferRequest(void *contents, size_t size, size_t nmemb, void *userp);
static int xferinfo(void *p, curl_off_t dltotal, curl_off_t dlnow, curl_off_t ultotal, curl_off_t ulnow);
#if LIBCURL_VERSION_NUM < 0x072000
/* for libcurl older than 7.32.0 (CURLOPT_PROGRESSFUNCTION) */
static int older_progress(void *p, double dltotal, double dlnow, double ultotal, double ulnow);
#endif
static size_t header_callback(char *buffer, size_t size, size_t nitems, void *userdata);

#if LIBCURL_VERSION_NUM >= 0x071000	// cURL 7.16.0+
static int sockopt_callback(void *clientp, curl_socket_t curlfd,
							curlsocktype purpose)
{
#if defined(WZ_OS_UNIX)
	// Set FD_CLOEXEC flag
	int sockopts = fcntl(curlfd, F_GETFD);
	if (sockopts != -1)
	{
		sockopts |= FD_CLOEXEC;
		if (fcntl(curlfd, F_SETFD, sockopts) == -1)
		{
			// Failed to set FD_CLOEXEC
			// Ignore and continue
		}
	}
#elif defined(WZ_OS_WIN)
	if (::SetHandleInformation((HANDLE)curlfd, HANDLE_FLAG_INHERIT, 0) == 0)
	{
		// Failed to set HANDLE_FLAG_INHERIT to 0
		// Ignore and continue
	}
#endif
	return CURL_SOCKOPT_OK;
}
#endif // LIBCURL_VERSION_NUM >= 0x071000	// cURL 7.16.0+

class URLTransferRequest
{
public:
	CURL *handle = nullptr;
	struct myprogress progress;
	std::shared_ptr<AsyncRequestImpl> requestHandle;

public:
	URLTransferRequest(const std::shared_ptr<AsyncRequestImpl>& requestHandle)
	: requestHandle(requestHandle)
	{ }

	virtual ~URLTransferRequest() {
		if (request_header_list != nullptr)
		{
			curl_slist_free_all(request_header_list);
		}
		if (handle != nullptr)
		{
			curl_easy_cleanup(handle);
			handle = nullptr;
		}
	}

	virtual URLRequestMethod method() const = 0;
	virtual const std::string& url() const = 0;
	virtual InternetProtocol protocol() const = 0;
	virtual bool noProxy() const = 0;
	virtual bool noFollowRedirects() const = 0;
	virtual uint32_t connectTimeoutMs() const = 0;
	virtual uint32_t totalTimeoutMs() const = 0;
	virtual std::string userAgent() const = 0;
	virtual const std::unordered_map<std::string, std::string>& requestHeaders() const = 0;
	virtual const char* requestBody() const = 0;
	virtual curl_off_t maxDownloadSize() const { return MAXIMUM_DOWNLOAD_SIZE; }
	virtual URLRequestAutoRetryStrategy retryStrategy() const = 0;

	virtual CURL* createCURLHandle()
	{
		// Clear any error message left over from a previous attempt
		// (libcurl only does this automatically since 7.60.0)
		curlErrorBuffer[0] = '\0';

		if (handle != nullptr)
		{
			// reuse already-created handle
			return handle;
		}

		// Create cURL easy handle
		handle = curl_easy_init();
		if (!handle)
		{
			// Something went wrong with curl_easy_init
			return nullptr;
		}

		// Have libcurl write detailed error messages (curl_easy_strerror() only gives a generic description of the CURLcode)
		curl_easy_setopt(handle, CURLOPT_ERRORBUFFER, curlErrorBuffer);

		auto requestMethod = method();
		curl_easy_setopt(handle, CURLOPT_CUSTOMREQUEST, to_string(requestMethod));

		curl_easy_setopt(handle, CURLOPT_URL, url().c_str());

#if LIBCURL_VERSION_NUM >= 0x071000	// cURL 7.16.0+
		curl_easy_setopt(handle, CURLOPT_SOCKOPTFUNCTION, sockopt_callback);
#endif

#if LIBCURL_VERSION_NUM >= 0x070A08 // CURLOPT_IPRESOLVE is available since cURL 7.10.8
		switch (protocol())
		{
			case InternetProtocol::IP_ANY:
				// default - do nothing
				break;
			case InternetProtocol::IPv4:
				curl_easy_setopt(handle, CURLOPT_IPRESOLVE, CURL_IPRESOLVE_V4);
				break;
			case InternetProtocol::IPv6:
				const curl_version_info_data * info = curl_version_info(CURLVERSION_NOW);
				if (info && ((info->features & CURL_VERSION_IPV6) != CURL_VERSION_IPV6))
				{
					// cURL was not compiled with IPv6 support - fail out
					curl_easy_cleanup(handle);
					handle = nullptr;
					return nullptr;
				}
				curl_easy_setopt(handle, CURLOPT_IPRESOLVE, CURL_IPRESOLVE_V6);
				break;
		}
#endif

		auto connectTimeoutMsVal = connectTimeoutMs();
		if (connectTimeoutMsVal > 0)
		{
#if LIBCURL_VERSION_NUM >= 0x071002 // cURL 7.16.2+
			curl_easy_setopt(handle, CURLOPT_CONNECTTIMEOUT_MS, static_cast<long>(connectTimeoutMsVal));
#endif
		}

		auto totalTimeoutMsVal = totalTimeoutMs();
		if (totalTimeoutMsVal > 0)
		{
#if LIBCURL_VERSION_NUM >= 0x071002 // cURL 7.16.2+
			curl_easy_setopt(handle, CURLOPT_TIMEOUT_MS, static_cast<long>(totalTimeoutMsVal));
#endif
		}

		if (noProxy())
		{
#if LIBCURL_VERSION_NUM >= 0x071304	// cURL 7.19.4+
			CURLcode proxyResult = curl_easy_setopt(handle, CURLOPT_NOPROXY, "*");
			if (proxyResult != CURLE_OK)
			{
				// Failed to disable proxy
				wzAsyncExecOnMainThread([proxyResult]{
					debug(LOG_NET, "cURL: Failed to set CURLOPT_NOPROXY: %d", static_cast<int>(proxyResult));
				});
			}
#else
			wzAsyncExecOnMainThread([]{
				debug(LOG_NET, "cURL: CURLOPT_NOPROXY is not supported");
			});
#endif
		}

		/* enable all supported built-in compressions */
		curl_easy_setopt(handle, CURLOPT_ACCEPT_ENCODING, "");
		curl_easy_setopt(handle, CURLOPT_HTTP_CONTENT_DECODING, 1L);

		const auto& _requestHeaders = requestHeaders();
		for (auto it : _requestHeaders)
		{
			const auto& header_key = it.first;
			const auto& header_value = it.second;
			std::string header_line = header_key + ": " + header_value;
			request_header_list = curl_slist_append(request_header_list, header_line.c_str());
		}
		if (request_header_list != nullptr)
		{
			curl_easy_setopt(handle, CURLOPT_HTTPHEADER, request_header_list);
		}

		auto specifiedUserAgent = userAgent();
		if (!specifiedUserAgent.empty())
		{
			curl_easy_setopt(handle, CURLOPT_USERAGENT, specifiedUserAgent.c_str());
		}

		if (requestMethod == URLRequestMethod::Post || requestMethod == URLRequestMethod::Patch)
		{
			const char* pRequestBody = requestBody();
			if (pRequestBody != nullptr)
			{
				/* pass in a pointer to the data - libcurl does not copy */
				curl_easy_setopt(handle, CURLOPT_POSTFIELDS, pRequestBody);
			}
		}

		if (hasWriteMemoryCallback())
		{
			curl_easy_setopt(handle, CURLOPT_WRITEFUNCTION, WriteMemoryCallback_URLTransferRequest);
			curl_easy_setopt(handle, CURLOPT_WRITEDATA, (void *)this);
		}
		curl_easy_setopt(handle, CURLOPT_HEADERFUNCTION, header_callback);
		curl_easy_setopt(handle, CURLOPT_HEADERDATA, (void *)this);
	#if LIBCURL_VERSION_NUM >= 0x075500		// cURL 7.85.0+
		/* only allow HTTP and HTTPS */
		curl_easy_setopt(handle, CURLOPT_PROTOCOLS_STR, "http,https");
	#elif LIBCURL_VERSION_NUM >= 0x071304	// cURL 7.19.4+
		/* only allow HTTP and HTTPS */
		curl_easy_setopt(handle, CURLOPT_PROTOCOLS, CURLPROTO_HTTP | CURLPROTO_HTTPS);
	#endif

		if (noFollowRedirects())
		{
			/* tell libcurl to NOT automatically follow redirection */
			curl_easy_setopt(handle, CURLOPT_FOLLOWLOCATION, 0L);
		}
		else
		{
			/* tell libcurl to follow redirection */
			curl_easy_setopt(handle, CURLOPT_FOLLOWLOCATION, 1L);
			/* set max redirects */
			curl_easy_setopt(handle, CURLOPT_MAXREDIRS, 10L);
		}

	#if LIBCURL_VERSION_NUM >= 0x075500		// cURL 7.85.0+
		/* only allow HTTP and HTTPS for redirections */
		curl_easy_setopt(handle, CURLOPT_REDIR_PROTOCOLS_STR, "http,https");
	#endif

		progress.request = this;
	#if LIBCURL_VERSION_NUM >= 0x072000
		/* xferinfo was introduced in 7.32.0, no earlier libcurl versions will
		   compile as they won't have the symbols around.

		   If built with a newer libcurl, but running with an older libcurl:
		   curl_easy_setopt() will fail in run-time trying to set the new
		   callback, making the older callback get used.

		   New libcurls will prefer the new callback and instead use that one even
		   if both callbacks are set. */

		curl_easy_setopt(handle, CURLOPT_XFERINFOFUNCTION, xferinfo);
		/* pass the struct pointer into the xferinfo function, note that this is
		   an alias to CURLOPT_PROGRESSDATA */
		curl_easy_setopt(handle, CURLOPT_XFERINFODATA, &progress);
	#else
		curl_easy_setopt(handle, CURLOPT_PROGRESSFUNCTION, older_progress);
		/* pass the struct pointer into the progress function */
		curl_easy_setopt(handle, CURLOPT_PROGRESSDATA, &progress);
	#endif

		curl_easy_setopt(handle, CURLOPT_NOPROGRESS, 0L);

	#if LIBCURL_VERSION_NUM >= 0x070B00	// cURL 7.11.0+
		/* refuse to download if larger than limit */
		curl_off_t downloadSizeLimit = maxDownloadSize();
		if (downloadSizeLimit > 0)
		{
			curl_easy_setopt(handle, CURLOPT_MAXFILESIZE_LARGE, downloadSizeLimit);
		}
	#endif

	#if LIBCURL_VERSION_NUM >= 0x070A00	// cURL 7.10.0+
		curl_easy_setopt(handle, CURLOPT_NOSIGNAL, 1L);
	#endif

		/* abort if slower than 30 bytes/sec during 60 seconds */
		curl_easy_setopt(handle, CURLOPT_LOW_SPEED_TIME, 60L);
		curl_easy_setopt(handle, CURLOPT_LOW_SPEED_LIMIT, 30L);

	#if LIBCURL_VERSION_NUM >= 0x074600	// cURL 7.70.0+
		// Schannel (the default TLS backend on Windows) checks certificate revocation by default,
		// and treats a revocation check that *cannot be performed* as a fatal error.
		//
		// With CURLSSLOPT_REVOKE_BEST_EFFORT, a certificate that is actually reported as revoked is
		// still rejected - only "revocation status unavailable" errors are ignored (just as browsers do).
		//
		// (This option is ignored by other TLS backends.)
		curl_easy_setopt(handle, CURLOPT_SSL_OPTIONS, static_cast<long>(CURLSSLOPT_REVOKE_BEST_EFFORT));
	#endif

		return handle;
	}

	virtual bool hasWriteMemoryCallback() = 0;
	virtual size_t writeMemoryCallback(void *contents, size_t size, size_t nmemb) = 0;
	virtual void resetWriteMemory() = 0;

	virtual bool onProgressUpdate(int64_t dltotal, int64_t dlnow, int64_t ultotal, int64_t ulnow) { return false; }

	virtual bool waitOnShutdown() const = 0;

	virtual URLRequestHandlingBehavior handleRequestDone(CURLcode result) { return URLRequestHandlingBehavior::Done(); }
	virtual void requestFailedToFinish(URLRequestFailureType type) { }

	size_t getNumRetries() const { return numRetries; }
	void incrementNumRetries()
	{
		resetWriteMemory();
		numRetries++;
	}

	// Returns the detailed error message libcurl wrote for the last transfer attempt (may be empty)
	std::string getCurlErrorDetails() const
	{
		size_t len = static_cast<size_t>(std::find(curlErrorBuffer, curlErrorBuffer + CURL_ERROR_SIZE, '\0') - curlErrorBuffer);
		while (len > 0 && (curlErrorBuffer[len - 1] == '\n' || curlErrorBuffer[len - 1] == '\r' || curlErrorBuffer[len - 1] == ' ' || curlErrorBuffer[len - 1] == '\t'))
		{
			--len;
		}
		// TLS backend error messages may come from the OS, localized in a non-UTF-8 codepage
		// Replace any invalid UTF-8 sequences
		std::string details;
		utf8::replace_invalid(curlErrorBuffer, curlErrorBuffer + len, std::back_inserter(details), '?');
		return details;
	}

protected:
	friend size_t header_callback(char *buffer, size_t size, size_t nitems, void *userdata);
	std::shared_ptr<HTTPResponseHeadersContainer> responseHeaders = std::make_shared<HTTPResponseHeadersContainer>();
private:
	struct curl_slist *request_header_list = nullptr;
	size_t numRetries = 0;
	char curlErrorBuffer[CURL_ERROR_SIZE] = {};
};

static size_t
WriteMemoryCallback_URLTransferRequest(void *contents, size_t size, size_t nmemb, void *userp)
{
	// expects that userp will be the URLTransferRequest
	if (!userp)
	{
		return 0;
	}

	URLTransferRequest* pRequest = static_cast<URLTransferRequest*>(userp);
	return pRequest->writeMemoryCallback(contents, size, nmemb);
}

/* this is how the CURLOPT_XFERINFOFUNCTION callback works */
static int xferinfo(void *p,
                    curl_off_t dltotal, curl_off_t dlnow,
                    curl_off_t ultotal, curl_off_t ulnow)
{
	int retValue = 0;
	struct myprogress *myp = (struct myprogress *)p;
	CURL *curl = myp->request->handle;
	TIMETYPE curtime = 0;

	curl_easy_getinfo(curl, TIMEOPT, &curtime);

	/* under certain circumstances it may be desirable for certain functionality
	 to only run every N seconds, in order to do this the transaction time can
	 be used */
	if((curtime - myp->lastruntime) >= MINIMAL_PROGRESS_FUNCTIONALITY_INTERVAL) {
		myp->lastruntime = curtime;
//		#ifdef TIME_IN_US
//		fprintf(stderr, "TOTAL TIME: %" CURL_FORMAT_CURL_OFF_T ".%06ld\r\n",
//				(curtime / 1000000), (long)(curtime % 1000000));
//		#else
//		fprintf(stderr, "TOTAL TIME: %f \r\n", curtime);
//		#endif

		retValue = myp->request->onProgressUpdate(dltotal, dlnow, ultotal, ulnow);
	}

	// prevent infinite download denial-of-service
	if(dlnow > myp->request->maxDownloadSize())
		return 1;
	return retValue;
}

#if LIBCURL_VERSION_NUM < 0x072000
/* for libcurl older than 7.32.0 (CURLOPT_PROGRESSFUNCTION) */
static int older_progress(void *p,
                          double dltotal, double dlnow,
                          double ultotal, double ulnow)
{
  return xferinfo(p,
                  (curl_off_t)dltotal,
                  (curl_off_t)dlnow,
                  (curl_off_t)ultotal,
                  (curl_off_t)ulnow);
}
#endif

static size_t header_callback(char *buffer, size_t size,
							  size_t nitems, void *userdata)
{
	/* received header is nitems * size long in 'buffer' NOT ZERO TERMINATED */
	/* 'userdata' is set with CURLOPT_HEADERDATA */
	if (userdata != nullptr && buffer != nullptr)
	{
		URLTransferRequest* pRequest = static_cast<URLTransferRequest*>(userdata);
		std::string header_line = std::string(buffer, size * nitems);
		const size_t header_separator = header_line.find_first_of(":");
		if (header_separator != std::string::npos)
		{
			std::string header_key = header_line.substr(0, header_separator);
			std::string header_value = header_line.substr(header_separator + 1);
			trim_str(header_key);
			trim_str(header_value);
			pRequest->responseHeaders->responseHeaders[header_key] = header_value;
		}
	}
	return nitems * size;
}

class RunningURLTransferRequestBase : public URLTransferRequest
{
public:
	virtual const URLRequestBase& getBaseRequest() const = 0;
public:
	RunningURLTransferRequestBase(const std::shared_ptr<AsyncRequestImpl>& requestHandle)
	: URLTransferRequest(requestHandle)
	{ }

	virtual URLRequestMethod method() const override
	{
		return URLRequestMethod::Get;
	}

	virtual const std::string& url() const override
	{
		return getBaseRequest().url;
	}

	virtual InternetProtocol protocol() const override
	{
		return getBaseRequest().protocol;
	}

	virtual bool noProxy() const override
	{
		return getBaseRequest().noProxy;
	}

	virtual bool noFollowRedirects() const override
	{
		return getBaseRequest().noFollowRedirects;
	}

	virtual uint32_t connectTimeoutMs() const override
	{
		return getBaseRequest().connectTimeoutMs;
	}

	virtual bool waitOnShutdown() const override
	{
		return getBaseRequest().waitOnShutdown;
	}

	virtual uint32_t totalTimeoutMs() const override
	{
		return getBaseRequest().totalTimeoutMs;
	}

	virtual std::string userAgent() const override
	{
		return getBaseRequest().userAgent;
	}

	virtual const std::unordered_map<std::string, std::string>& requestHeaders() const override
	{
		return getBaseRequest().getRequestHeaders();
	}

	virtual const char* requestBody() const override
	{
		return nullptr;
	}

	virtual URLRequestAutoRetryStrategy retryStrategy() const override
	{
		return URLRequestAutoRetryStrategy::None();
	}

	virtual bool onProgressUpdate(int64_t dltotal, int64_t dlnow, int64_t ultotal, int64_t ulnow) override
	{
		auto request = getBaseRequest();
		if (request.progressCallback)
		{
			request.progressCallback(request.url, dltotal, dlnow);
		}
		return false;
	}

	virtual URLRequestHandlingBehavior handleRequestDone(CURLcode result) override
	{
		long code;
		if (curl_easy_getinfo(handle, CURLINFO_RESPONSE_CODE, &code) != CURLE_OK)
		{
			code = 0;
		}

		optional<std::string> primaryIp;
		char *tmpIp = nullptr;
		if (curl_easy_getinfo(handle, CURLINFO_PRIMARY_IP, &tmpIp) == CURLE_OK && tmpIp)
		{
			primaryIp = std::string(tmpIp);
			tmpIp = nullptr;
		}

		if (result == CURLE_OK)
		{
			return onResponse(CURLHTTPResponseDetails(result, code, primaryIp, responseHeaders));
		}
		else
		{
			URLRequestFailureType failureType = URLRequestFailureType::TRANSFER_FAILED;
			switch (result)
			{
				case CURLE_OPERATION_TIMEOUTED:
					failureType = URLRequestFailureType::OPERATION_TIMEOUT;
					break;
				case CURLE_COULDNT_RESOLVE_HOST:
				case CURLE_COULDNT_CONNECT:
				case CURLE_SSL_CONNECT_ERROR:
					failureType = URLRequestFailureType::COULDNT_CONNECT;
					break;
				default:
					break;
			}
			onFailure(failureType, std::make_shared<CURLHTTPResponseDetails>(result, code, primaryIp, responseHeaders, getCurlErrorDetails()));
			return URLRequestHandlingBehavior::Done();
		}
	}

	virtual void requestFailedToFinish(URLRequestFailureType type) override
	{
		ASSERT_OR_RETURN(, type != URLRequestFailureType::TRANSFER_FAILED, "TRANSFER_FAILED should be handled by handleRequestDone");
		onFailure(type, nullptr);
	}

private:
	virtual URLRequestHandlingBehavior onResponse(const CURLHTTPResponseDetails& responseDetails) = 0;

	void onFailure(URLRequestFailureType type, const std::shared_ptr<CURLHTTPResponseDetails>& transferDetails)
	{
		auto request = getBaseRequest();

		const std::string& url = request.url;
		const std::string failureDescription = (transferDetails) ? describeCURLFailure(*transferDetails) : std::string("no details");

		if (transferDetails && isCURLTLSError(transferDetails->curlResult()))
		{
			// TLS failures are often caused by the local system's configuration, so always log them
			// (with the TLS backend's detailed error) to help diagnose user reports.
			std::string urlOrigin = urlOriginForLogging(url);
			const curl_version_info_data * info = curl_version_info(CURLVERSION_NOW);
			std::string sslVersion = (info && info->ssl_version) ? info->ssl_version : "unknown";
			wzAsyncExecOnMainThread([urlOrigin, sslVersion, failureDescription]{
				debug(LOG_INFO, "cURL: TLS failure connecting to %s [%s]: %s", urlOrigin.c_str(), sslVersion.c_str(), failureDescription.c_str());
			});
		}

		switch (type)
		{
			case URLRequestFailureType::INITIALIZE_REQUEST_ERROR:
				wzAsyncExecOnMainThread([url]{
					debug(LOG_NET, "cURL: Failed to initialize request for (%s)", url.c_str());
				});
				break;
			case URLRequestFailureType::OPERATION_TIMEOUT:
				wzAsyncExecOnMainThread([url, failureDescription]{
					debug(LOG_NET, "cURL: Request timeout for (%s): %s", url.c_str(), failureDescription.c_str());
				});
				break;
			case URLRequestFailureType::COULDNT_CONNECT:
				wzAsyncExecOnMainThread([url, failureDescription]{
					debug(LOG_NET, "cURL: Couldn't connect for (%s): %s", url.c_str(), failureDescription.c_str());
				});
				break;
			case URLRequestFailureType::TRANSFER_FAILED:
				if (!transferDetails)
				{
					wzAsyncExecOnMainThread([url]{
						debug(LOG_ERROR, "cURL: Request for (%s) failed - but no transfer failure details provided!", url.c_str());
					});
				}
				else
				{
					long httpStatusCode = transferDetails->httpStatusCode();
					wzAsyncExecOnMainThread([url, failureDescription, httpStatusCode]{
						debug(LOG_NET, "cURL: Request for (%s) failed with %s, and HTTP response code: %ld", url.c_str(), failureDescription.c_str(), httpStatusCode);
					});
				}
				break;
			case URLRequestFailureType::CANCELLED:
				wzAsyncExecOnMainThread([url]{
					debug(LOG_NET, "cURL: Request for (%s) was cancelled", url.c_str());
				});
				break;
			case URLRequestFailureType::CANCELLED_BY_SHUTDOWN:
				wzAsyncExecOnMainThread([url]{
					debug(LOG_NET, "cURL: Request for (%s) was cancelled by application shutdown", url.c_str());
				});
				break;
		}

		if (request.onFailure)
		{
			request.onFailure(request.url, type, transferDetails);
		}
	}
};

class RunningURLDataRequest : public RunningURLTransferRequestBase
{
public:
	URLDataRequest request;
	std::shared_ptr<MemoryStruct> chunk;
private:
	curl_off_t _maxDownloadSize = MAXIMUM_IN_MEMORY_DOWNLOAD_SIZE; // 512 MB, default max download limit

public:
	RunningURLDataRequest(const URLDataRequest& request, const std::shared_ptr<AsyncRequestImpl>& requestHandle)
	: RunningURLTransferRequestBase(requestHandle)
	, request(request)
	{
		chunk = std::make_shared<MemoryStruct>();
		if (request.maxDownloadSizeLimit > 0)
		{
			_maxDownloadSize = std::min(request.maxDownloadSizeLimit, static_cast<curl_off_t>(MAXIMUM_IN_MEMORY_DOWNLOAD_SIZE));
		}
	}

	virtual URLRequestMethod method() const override
	{
		return request.method();
	}

	virtual const char* requestBody() const override
	{
		if (request.requestBody().empty())
		{
			return nullptr;
		}
		return request.requestBody().c_str();
	}

	virtual URLRequestAutoRetryStrategy retryStrategy() const override
	{
		return request.autoRetryStrategy;
	}

	virtual const URLRequestBase& getBaseRequest() const override
	{
		return request;
	}

	virtual curl_off_t maxDownloadSize() const override
	{
		// For downloading to memory, set a lower default max download limit
		return _maxDownloadSize;
	}

	virtual bool hasWriteMemoryCallback() override { return true; }
	virtual size_t writeMemoryCallback(void *contents, size_t size, size_t nmemb) override
	{
		size_t realsize = size * nmemb;
		if (realsize == 0) {
			return 0;
		}

		MemoryStruct *mem = chunk.get();

		const size_t maxSize = static_cast<size_t>(maxDownloadSize());
		if (realsize > maxSize || mem->size + 1 > maxSize - realsize)
		{
			// Returning less than realsize makes curl abort the transfer (CURLE_WRITE_ERROR)
			debug(LOG_NET, "Response exceeds the maximum download size (%zu bytes): %s", maxSize, request.url.c_str());
			return 0;
		}
		size_t newBufferSize = mem->size + realsize + 1;

		char *ptr = (char*) realloc(mem->memory, newBufferSize);
		if (ptr == NULL) {
			/* out of memory! */
			return 0;
		}

		mem->memory = ptr;
		memcpy(&(mem->memory[mem->size]), contents, realsize);
		mem->size += realsize;
		mem->memory[mem->size] = 0;

		return realsize;
	}
	virtual void resetWriteMemory() override
	{
		chunk = std::make_shared<MemoryStruct>();
	}

private:
	URLRequestHandlingBehavior onResponse(const CURLHTTPResponseDetails& responseDetails) override
	{
		if (request.onResponse)
		{
			return request.onResponse(request.url, responseDetails, chunk);
		}
		return URLRequestHandlingBehavior::Done();
	}
};

class RunningURLFileDownloadRequest : public RunningURLTransferRequestBase
{
public:
	URLFileDownloadRequest request;
	FILE *outFile = nullptr;

	RunningURLFileDownloadRequest(const URLFileDownloadRequest& request, const std::shared_ptr<AsyncRequestImpl>& requestHandle)
	: RunningURLTransferRequestBase(requestHandle)
	, request(request)
	{
		openFileForWriting(request.resumePartialFile);
	}

	virtual ~RunningURLFileDownloadRequest()
	{
		if (outFile)
		{
			fclose(outFile);
			outFile = nullptr;
		}
	}

	virtual const URLRequestBase& getBaseRequest() const override
	{
		return request;
	}

	virtual CURL* createCURLHandle() override
	{
		CURL* newHandle = RunningURLTransferRequestBase::createCURLHandle();
		if (newHandle != nullptr && request.resumePartialFile)
		{
			// No content encoding, so the bytes on disk are the file's own and the rest can be appended
			curl_easy_setopt(newHandle, CURLOPT_ACCEPT_ENCODING, nullptr);
			curl_easy_setopt(newHandle, CURLOPT_HTTP_CONTENT_DECODING, 0L);
			// (Also resets it to 0 when a retry starts over, as the handle is reused)
			curl_easy_setopt(newHandle, CURLOPT_RESUME_FROM_LARGE, resumeFrom);
		}
		return newHandle;
	}

	virtual bool hasWriteMemoryCallback() override { return true; }
	virtual size_t writeMemoryCallback(void *contents, size_t size, size_t nmemb) override
	{
		if (!outFile) return 0;
		if (request.resumePartialFile)
		{
			// Only write the file's own bytes (never an error response's body, and only a 206 when continuing)
			long code = 0;
			if (curl_easy_getinfo(handle, CURLINFO_RESPONSE_CODE, &code) != CURLE_OK
				|| ((resumeFrom > 0) ? (code != 206) : (code != 200 && code != 206)))
			{
				return size * nmemb; // discard
			}
			// Nothing more once canceled: another request may continue the file
			// (the lock makes urlRequestSetCancelFlag() wait for a write under way)
			wzMutexLock(urlRequestMutex);
			stoppedByCancel = requestHandle->cancelFlag;
			const size_t written = (stoppedByCancel) ? 0 : fwrite(contents, size, nmemb, outFile);
			wzMutexUnlock(urlRequestMutex);
			return written;
		}
		size_t written = fwrite(contents, size, nmemb, outFile);
		return written;
	}
	virtual void resetWriteMemory() override
	{
		// Reopen the file for writing (from the start, unless continuing a partial file)
		try {
			openFileForWriting(request.resumePartialFile && !restartFromScratch);
		}
		catch (const std::exception &e)
		{
			// Without a file, the next attempt fails in writeMemoryCallback()
			std::string errorMessage = e.what();
			wzAsyncExecOnMainThread([errorMessage]{
				debug(LOG_NET, "cURL: Failed to retry a file download: %s", errorMessage.c_str());
			});
		}
	}

	virtual bool onProgressUpdate(int64_t dltotal, int64_t dlnow, int64_t ultotal, int64_t ulnow) override
	{
		// Count the bytes already on disk
		if (resumeFrom > 0)
		{
			if (dltotal > 0)
			{
				dltotal += resumeFrom;
			}
			dlnow += resumeFrom;
		}
		return RunningURLTransferRequestBase::onProgressUpdate(dltotal, dlnow, ultotal, ulnow);
	}

	virtual URLRequestHandlingBehavior handleRequestDone(CURLcode result) override
	{
		if (outFile)
		{
			if (fclose(outFile) != 0 && result == CURLE_OK)
			{
				result = CURLE_WRITE_ERROR;
			}
			outFile = nullptr;
		}

		if (stoppedByCancel)
		{
			// (the write refused stopped the transfer: report it as canceled, not as failed)
			requestFailedToFinish(URLRequestFailureType::CANCELLED);
			return URLRequestHandlingBehavior::Done();
		}

		if (result == CURLE_RANGE_ERROR && resumeFrom > 0 && !restartFromScratch)
		{
			// cURL reports any response without a Content-Range this way, errors included
			long code = 0;
			if (curl_easy_getinfo(handle, CURLINFO_RESPONSE_CODE, &code) == CURLE_OK && code == 200)
			{
				// The server can't send just the rest of the file, so download all of it again
				restartFromScratch = true;
				return URLRequestHandlingBehavior::RetryAfter(std::chrono::milliseconds(0));
			}
		}

		return RunningURLTransferRequestBase::handleRequestDone(result);
	}

private:
	URLRequestHandlingBehavior onResponse(const CURLHTTPResponseDetails& responseDetails) override
	{
		if (request.onResponse)
		{
			request.onResponse(request.url, responseDetails, request.outFilePath);
		}
		return URLRequestHandlingBehavior::Done();
	}

	void openFileForWriting(bool append)
	{
		if (outFile)
		{
			fclose(outFile);
			outFile = nullptr;
		}
		resumeFrom = 0;

#if defined(WZ_OS_WIN)
		// On Windows, path strings passed to fopen() are interpreted using the ANSI or OEM codepage
		// (and not as UTF-8). To support Unicode paths, the string must be converted to a wide-char
		// string and passed to _wfopen.
		int wstr_len = MultiByteToWideChar(CP_UTF8, 0, request.outFilePath.c_str(), -1, NULL, 0);
		if (wstr_len <= 0)
		{
			DWORD dwError = GetLastError();
			std::ostringstream errMsg;
			errMsg << "Could not not convert string from UTF-8; MultiByteToWideChar failed with error " << dwError << ": " << request.outFilePath;
			throw std::runtime_error(errMsg.str());
			return;
		}
		std::vector<wchar_t> wstr_filename(wstr_len, 0);
		if (MultiByteToWideChar(CP_UTF8, 0, request.outFilePath.c_str(), -1, &wstr_filename[0], wstr_len) == 0)
		{
			DWORD dwError = GetLastError();
			std::ostringstream errMsg;
			errMsg << "Could not not convert string from UTF-8; MultiByteToWideChar[2] failed with error " << dwError << ": " << request.outFilePath;
			throw std::runtime_error(errMsg.str());
			return;
		}
		outFile = _wfopen(&wstr_filename[0], (append) ? L"ab" : L"wb");
#else
		outFile = fopen(request.outFilePath.c_str(), (append) ? "ab" : "wb");
#endif
		if (!outFile)
		{
			std::ostringstream errMsg;
			errMsg << "Could not not open file for output: " << request.outFilePath;
			throw std::runtime_error(errMsg.str());
		}

		if (request.resumePartialFile)
		{
			// Unbuffered: each write is on disk as it returns (none is left to land after a cancel)
			setvbuf(outFile, nullptr, _IONBF, 0);
		}

		if (append)
		{
			// Continue after what's already there
#if defined(WZ_OS_WIN)
			if (_fseeki64(outFile, 0, SEEK_END) == 0)
			{
				resumeFrom = std::max<curl_off_t>(_ftelli64(outFile), 0);
			}
#else
			if (fseeko(outFile, 0, SEEK_END) == 0)
			{
				resumeFrom = std::max<curl_off_t>(ftello(outFile), 0);
			}
#endif
		}

#if defined(WZ_OS_UNIX)
		int fd = fileno(outFile);
		if (fd != -1)
		{
			fcntl(fd, F_SETFD, FD_CLOEXEC);
		}
#endif
	}

private:
	curl_off_t resumeFrom = 0;        // where this attempt continues the file from (0 from the start)
	bool restartFromScratch = false;  // the server couldn't continue the file, so it's downloaded again
	bool stoppedByCancel = false;     // a write was refused as the request was canceled
};

static std::list<URLTransferRequest*> newUrlRequests;

/** This runs in a separate thread */
static int urlRequestThreadFunc(void *)
{
	// initialize cURL
	CURLM *multi_handle = curl_multi_init();

	std::list<std::pair<URLTransferRequest*, std::chrono::steady_clock::time_point>> delayedTransfers;
	std::list<URLTransferRequest*> runningTransfers;
	int transfers_running = 0;
	CURLMcode multiCode = CURLM_OK;

	auto performTransfers = [&](bool shuttingDown) -> bool {
		multiCode = curl_multi_perform ( multi_handle, &transfers_running );
		if (multiCode == CURLM_OK )
		{
			/* wait for activity, timeout or "nothing" */
		#if LIBCURL_VERSION_NUM >= 0x071C00	// cURL 7.28.0+ required for curl_multi_wait
			multiCode = curl_multi_wait ( multi_handle, NULL, 0, 1000, NULL);
		#else
			#error "Needs a fallback for lack of curl_multi_wait (or, even better, update libcurl!)"
		#endif
		}
		if (multiCode != CURLM_OK)
		{
			fprintf(stderr, "curl_multi failed, code %d.\n", multiCode);
			return false;
		}

		// Handle finished transfers
		CURLMsg *msg; /* for picking up messages with the transfer status */
		int msgs_left; /* how many messages are left */
		while((msg = curl_multi_info_read(multi_handle, &msgs_left))) {
			if(msg->msg == CURLMSG_DONE) {
				CURL *e = msg->easy_handle;
				CURLcode result = msg->data.result;

				curl_multi_remove_handle(multi_handle, e);

				// printf("HTTP transfer completed with status %d\n", msg->data.result);

				/* Find out which handle this message is about */
				auto it = std::find_if(runningTransfers.begin(), runningTransfers.end(), [e](const URLTransferRequest* req) {
					return req->handle == e;
				});

				if (it != runningTransfers.end())
				{
					URLTransferRequest* urlTransfer = *it;
					runningTransfers.erase(it);

					auto retryStrategy = urlTransfer->retryStrategy();
					if (!shuttingDown && retryStrategy.maxRetries() > 0)
					{
						if (result == CURLE_OK)
						{
							long httpResponseCode = 0;
							if (curl_easy_getinfo(urlTransfer->handle, CURLINFO_RESPONSE_CODE, &httpResponseCode) != CURLE_OK)
							{
								httpResponseCode = 0;
							}

							if (retryStrategy.shouldRetryOnHttpResponseCode(httpResponseCode) && urlTransfer->getNumRetries() < retryStrategy.maxRetries())
							{
								urlTransfer->incrementNumRetries();

								curl_off_t retryAfterSeconds = 0;
								curl_easy_getinfo(urlTransfer->handle, CURLINFO_RETRY_AFTER, &retryAfterSeconds);
								retryAfterSeconds = std::clamp<curl_off_t>(retryAfterSeconds, 0, 3600);

								auto minRetryDelay = std::min(retryStrategy.minDelay() * static_cast<std::chrono::milliseconds::rep>(urlTransfer->getNumRetries()), retryStrategy.maxDelay());

								auto delayMS = std::clamp(std::chrono::milliseconds(retryAfterSeconds * 1000), minRetryDelay, retryStrategy.maxDelay());
								auto retryAfterTime = std::chrono::steady_clock::now() + delayMS;

								delayedTransfers.push_back({urlTransfer, retryAfterTime});
								continue;
							}
						}
					}

					auto responseBehavior = urlTransfer->handleRequestDone(result);
					switch (responseBehavior.strategy())
					{
						case URLRequestHandlingBehavior::Strategy::RetryAfter:
							if (!shuttingDown)
							{
								urlTransfer->incrementNumRetries();
								delayedTransfers.push_back({urlTransfer, std::chrono::steady_clock::now() + responseBehavior.delay()});
								break;
							}
							// If shutting down, don't retry!
							// fall-through
						case URLRequestHandlingBehavior::Strategy::Done:
							delete urlTransfer;
							break;
					}
				}
				else
				{
					// log failure to find request in running transfers list
					wzAsyncExecOnMainThread([]{
						debug(LOG_ERROR, "Failed to find request in running transfers list");
					});
					curl_easy_cleanup(e);
				}
			}
		}

		return true;
	};

	// must be called while urlRequestMutex is held!
	auto processDelayedTransfers_WhileLockIsHeld = [&]() -> int32_t {
		int32_t minDelayMS = std::numeric_limits<int32_t>::max();
		if (!delayedTransfers.empty())
		{
			// Check if any have reached their delay, and if so re-add to newUrlRequests
			auto now = std::chrono::steady_clock::now();
			for (auto it = delayedTransfers.begin(); it != delayedTransfers.end(); /* no increment here */)
			{
				if (it->first->requestHandle->cancelFlag) // must be checked while holding the urlRequestMutex
				{
					it->first->requestFailedToFinish(URLRequestFailureType::CANCELLED);
					delete it->first;
					it = delayedTransfers.erase(it);
					continue;
				}

				if (it->second < now)
				{
					newUrlRequests.push_back(it->first);
					it = delayedTransfers.erase(it);
				}
				else
				{

					auto millisecondsToWait = std::chrono::duration_cast<std::chrono::milliseconds>(it->second - now).count();
					millisecondsToWait = std::min(millisecondsToWait, static_cast<std::chrono::milliseconds::rep>(std::numeric_limits<int32_t>::max()));
					minDelayMS = std::min<int32_t>(minDelayMS, static_cast<int32_t>(millisecondsToWait));
					++it;
				}
			}
		}
		return minDelayMS;
	};

	// must be called while urlRequestMutex is held!
	auto processNewUrlRequests_WhileLockIsHeld = [&](bool shuttingDown) {
		// Start handling new requests
		while (!newUrlRequests.empty())
		{
			URLTransferRequest* newRequest = newUrlRequests.front();
			newUrlRequests.pop_front();

			// if shuttingDown, only process waitOnShutdown requests
			if (shuttingDown && !newRequest->waitOnShutdown())
			{
				newRequest->requestFailedToFinish(URLRequestFailureType::CANCELLED_BY_SHUTDOWN);
				delete newRequest;
				continue; // skip to next request
			}

			// Create cURL easy handle
			if (!newRequest->createCURLHandle())
			{
				// something went wrong creating the handle
				newRequest->requestFailedToFinish(URLRequestFailureType::INITIALIZE_REQUEST_ERROR);
				delete newRequest;
				continue; // skip to next request
			}

			// Add to multi-handle
			multiCode = curl_multi_add_handle(multi_handle, newRequest->handle);
			if (multiCode != CURLM_OK)
			{
				// curl_multi_add_handle failed
				wzAsyncExecOnMainThread([multiCode]{
					debug(LOG_ERROR, "curl_multi_add_handle failed: %d", multiCode);
				});
				newRequest->requestFailedToFinish(URLRequestFailureType::INITIALIZE_REQUEST_ERROR);
				delete newRequest;
				continue; // skip to next request
			}
			runningTransfers.push_back(newRequest);
		}
		newUrlRequests.clear();
	};

	wzMutexLock(urlRequestMutex);
	while (!urlRequestQuit)
	{
		int32_t minDelayMS = processDelayedTransfers_WhileLockIsHeld();

		if (newUrlRequests.empty() && transfers_running == 0)
		{
			wzMutexUnlock(urlRequestMutex);
			if (delayedTransfers.empty())
			{
				wzSemaphoreWait(urlRequestSemaphore);  // Go to sleep until needed.
			}
			else
			{
				// Wait for a specific limited time for a new transfer request
				// (or loop and recheck if delayedTransfers have reached their delay)
				wzSemaphoreWaitTimeout(urlRequestSemaphore, minDelayMS);
			}
			wzMutexLock(urlRequestMutex);
			continue;
		}

		// Start handling new requests
		processNewUrlRequests_WhileLockIsHeld(false);

		// take out any requests that have been signaled to cancel
		std::vector<URLTransferRequest*> canceledTransfers;
		auto it = runningTransfers.begin();
		while (it != runningTransfers.end())
		{
			URLTransferRequest* runningTransfer = *it;
			if (runningTransfer->requestHandle->cancelFlag) // must be checked while holding the urlRequestMutex
			{
				canceledTransfers.push_back(runningTransfer);
				it = runningTransfers.erase(it);
			}
			else
			{
				++it;
			}
		}

		wzMutexUnlock(urlRequestMutex); // when canceling / performing / waiting on curl requests, unlock the mutex

		for (auto canceledTransfer : canceledTransfers)
		{
			curl_multi_remove_handle(multi_handle, canceledTransfer->handle); // (may wait for a host name lookup)
			canceledTransfer->requestFailedToFinish(URLRequestFailureType::CANCELLED);
			delete canceledTransfer;
		}

		performTransfers(false);

		wzMutexLock(urlRequestMutex);
	}

	// while signaled to quit, there might be one or more new requests that have yet to be started,
	// which need to be processed before fully shutting down
	processDelayedTransfers_WhileLockIsHeld();
	processNewUrlRequests_WhileLockIsHeld(true);

	// unlock the mutex - we're now done with protected state
	wzMutexUnlock(urlRequestMutex);

	// cancel any running transfers which are *not* flagged to waitOnShutdown()
	auto it = runningTransfers.begin();
	while (it != runningTransfers.end())
	{
		URLTransferRequest* runningTransfer = *it;
		if (!runningTransfer->waitOnShutdown())
		{
			curl_multi_remove_handle(multi_handle, runningTransfer->handle);
			runningTransfer->requestFailedToFinish(URLRequestFailureType::CANCELLED_BY_SHUTDOWN);
			delete runningTransfer;
			it = runningTransfers.erase(it);
		}
		else
		{
			++it;
		}
	}

	// Wait for all remaining ("waitOnShutdown") transfers to complete
	auto waitForTransfersStart = std::chrono::high_resolution_clock::now();
	while (!runningTransfers.empty())
	{
		performTransfers(true);
		if (std::chrono::high_resolution_clock::now() - waitForTransfersStart >= std::chrono::seconds(MAX_WAIT_ON_SHUTDOWN_SECONDS))
		{
			printf("Failed to finish all \"waitOnShutdown\" transfers before timeout: %d\n", MAX_WAIT_ON_SHUTDOWN_SECONDS);
			break;
		}
	}

	for (auto runningTransfer : runningTransfers)
	{
		curl_multi_remove_handle(multi_handle, runningTransfer->handle);
		runningTransfer->requestFailedToFinish(URLRequestFailureType::CANCELLED_BY_SHUTDOWN);
		delete runningTransfer;
	}
	runningTransfers.clear();

	curl_multi_cleanup(multi_handle);

	for (auto delayed : delayedTransfers)
	{
		auto runningTransfer = delayed.first;
		runningTransfer->requestFailedToFinish(URLRequestFailureType::CANCELLED_BY_SHUTDOWN);
		delete runningTransfer;
	}
	delayedTransfers.clear();

	return 0;
}

AsyncURLRequestHandle urlRequestData(const URLDataRequest& request)
{
	ASSERT_OR_RETURN(nullptr, !request.url.empty(), "A valid request must specify a URL");
	ASSERT_OR_RETURN(nullptr, request.maxDownloadSizeLimit <= (curl_off_t)MAXIMUM_IN_MEMORY_DOWNLOAD_SIZE, "Requested maxDownloadSizeLimit exceeds maximum in-memory download size limit %zu", (size_t)MAXIMUM_IN_MEMORY_DOWNLOAD_SIZE);
	std::shared_ptr<AsyncRequestImpl> requestHandle = std::make_shared<AsyncRequestImpl>();
	RunningURLDataRequest *pNewRequest = new RunningURLDataRequest(request, requestHandle);
	wzMutexLock(urlRequestMutex);
	bool isFirstJob = newUrlRequests.empty();
	newUrlRequests.push_back(pNewRequest);
	wzMutexUnlock(urlRequestMutex);

	if (isFirstJob)
	{
		wzSemaphorePost(urlRequestSemaphore);  // Wake up processing thread.
	}
	return requestHandle;
}

AsyncURLRequestHandle urlDownloadFile(const URLFileDownloadRequest& request)
{
	ASSERT_OR_RETURN(nullptr, !request.url.empty(), "A valid request must specify a URL");
	ASSERT_OR_RETURN(nullptr, !request.outFilePath.empty(), "A valid request must specify an output filepath");
	RunningURLFileDownloadRequest *pNewRequest = nullptr;
	std::shared_ptr<AsyncRequestImpl> requestHandle = std::make_shared<AsyncRequestImpl>();
	try {
		pNewRequest = new RunningURLFileDownloadRequest(request, requestHandle);
	}
	catch (const std::exception &e)
	{
		debug(LOG_ERROR, "Failed to create new file download request with error: %s", e.what());
		if (request.onFailure)
		{
			request.onFailure(request.url, URLRequestFailureType::INITIALIZE_REQUEST_ERROR, nullptr);
		}
		return nullptr;
	}
	wzMutexLock(urlRequestMutex);
	bool isFirstJob = newUrlRequests.empty();
	newUrlRequests.push_back(pNewRequest);
	wzMutexUnlock(urlRequestMutex);

	if (isFirstJob)
	{
		wzSemaphorePost(urlRequestSemaphore);  // Wake up processing thread.
	}
	return requestHandle;
}

void urlRequestSetCancelFlag(AsyncURLRequestHandle requestHandle)
{
	std::shared_ptr<AsyncRequestImpl> pRequestImpl = std::dynamic_pointer_cast<AsyncRequestImpl>(requestHandle);
	if (pRequestImpl)
	{
		wzMutexLock(urlRequestMutex);
		pRequestImpl->cancelFlag = true;
		wzMutexUnlock(urlRequestMutex);
	}
}

#if LIBCURL_VERSION_NUM >= 0x073800 // cURL 7.56.0+
std::vector<std::pair<std::string, curl_sslbackend>> listSSLBackends()
{
	// List available cURL SSL backends
	std::vector<std::pair<std::string, curl_sslbackend>> output;

	const curl_ssl_backend **list;
	int i;
	CURLsslset result = curl_global_sslset((curl_sslbackend)-1, NULL, &list);
	if(result != CURLSSLSET_UNKNOWN_BACKEND)
	{
		return output;
	}
	for(i = 0; list[i]; i++)
	{
		output.push_back({list[i]->name, list[i]->id});
	}
	return output;
}
#endif

void urlRequestOutputDebugInfo()
{
	const curl_version_info_data * info = curl_version_info(CURLVERSION_NOW);
	if (info->age >= 0)
	{
		debug(LOG_WZ, "cURL: %s", info->version);
		debug(LOG_WZ, "- SSL: %s", info->ssl_version);

		#if LIBCURL_VERSION_NUM >= 0x073800 // cURL 7.56.0+
		if (!!(info->features & CURL_VERSION_MULTI_SSL))
		{
			auto availableSSLBackends = listSSLBackends();
			std::string sslBackendStr;
			for (const auto &backend : availableSSLBackends)
			{
				if (!sslBackendStr.empty())
				{
					sslBackendStr += ",";
				}
				sslBackendStr += backend.first;
			}
			debug(LOG_WZ, "- Available SSL backends: %s", sslBackendStr.c_str());
		}
		#endif
		#if LIBCURL_VERSION_NUM >= 0x070A07 // cURL 7.10.7+
		debug(LOG_WZ, "- AsynchDNS: %d", !!(info->features & CURL_VERSION_ASYNCHDNS));
		#endif
	}

	if (info->age >= 1)
	{
		if (info->ares)
		{
			debug(LOG_WZ, "- ares: %s", info->ares);
		}
	}
	if (info->age >= 2)
	{
		if (info->libidn)
		{
			debug(LOG_WZ, "- libidn: %s", info->libidn);
		}
	}
}

void urlSelectSSLBackend()
{
#if LIBCURL_VERSION_NUM >= 0x073800 // cURL 7.56.0+
	auto availableSSLBackends = listSSLBackends();
	if (availableSSLBackends.empty())
	{
		// Could not retrieve ssl backend list - libcurl is probably a slightly older version built with only a single ssl backend
		return;
	}
	const std::vector<curl_sslbackend> backendPreferencesOrder = {CURLSSLBACKEND_SCHANNEL, CURLSSLBACKEND_GNUTLS};
	std::vector<curl_sslbackend> ignoredBackends;
#if !defined(USE_OPENSSL_LOCKS_INIT) && !defined(CURL_OPENSSL_DOES_NOT_REQUIRE_LOCKS_INIT)
	// Did not compile with support for thread-safety / locks for OpenSSL, so ignore it
	ignoredBackends.push_back(CURLSSLBACKEND_OPENSSL);
#endif
#if !defined(USE_OLD_GNUTLS_LOCKS_INIT) && !defined(CURL_GNUTLS_DOES_NOT_REQUIRE_LOCKS_INIT)
	// Did not compile with support for thread-safety / locks for GnuTLS, so ignore it
	ignoredBackends.push_back(CURLSSLBACKEND_GNUTLS);
#endif
	if (!ignoredBackends.empty())
	{
		availableSSLBackends.erase(std::remove_if(availableSSLBackends.begin(),
					   availableSSLBackends.end(),
					   [ignoredBackends](const std::pair<std::string, curl_sslbackend>& backend)
		{
			return std::find(ignoredBackends.begin(), ignoredBackends.end(), backend.second) != ignoredBackends.end();
		}),
		availableSSLBackends.end());
	}
	if (!availableSSLBackends.empty())
	{
		curl_sslbackend sslBackendChoice = availableSSLBackends.front().second;
		for (const auto& preferredBackend : backendPreferencesOrder)
		{
			auto it = std::find_if(availableSSLBackends.begin(), availableSSLBackends.end(), [preferredBackend](const std::pair<std::string, curl_sslbackend>& backend) {
				return backend.second == preferredBackend;
			});
			if (it != availableSSLBackends.end())
			{
				sslBackendChoice = it->second;
				break;
			}
		}
		if (sslBackendChoice != CURLSSLBACKEND_NONE)
		{
			CURLsslset result = curl_global_sslset(sslBackendChoice, nullptr, nullptr);
			if (result == CURLSSLSET_OK)
			{
				debug(LOG_WZ, "cURL: selected SSL backend: %d", sslBackendChoice);
			}
			else
			{
				debug(LOG_WZ, "cURL: failed to select SSL backend (%d) with error: %d", sslBackendChoice, result);
			}
		}
	}
	else
	{
		debug(LOG_INFO, "cURL has no available thread-safe SSL backends to configure");
		for (const auto& ignoredBackend : ignoredBackends)
		{
			debug(LOG_INFO, "(Ignored backend: %d (build did not permit thread-safe configuration)", ignoredBackend);
		}
	}
#else
	/* do nothing */
	return;
#endif
}

void urlRequestInit()
{
	/* Must be called *before* curl_global_init */
	urlSelectSSLBackend();

	/* Must initialize libcurl before any threads are started */
	CURLcode result = curl_global_init(CURL_GLOBAL_ALL);
	if (result != CURLE_OK)
	{
		debug(LOG_ERROR, "curl_global_init failed: %d", result);
	}

	init_locks();

	if (!verify_curl_ssl_thread_safe_setup())
	{
		debug(LOG_ERROR, "curl initialized, but ssl backend could not be configured to be thread-safe");
	}

	// start background thread for processing HTTP requests
	urlRequestQuit = false;

	if (!urlRequestThread)
	{
		urlRequestMutex = wzMutexCreate();
		urlRequestSemaphore = wzSemaphoreCreate(0);
		urlRequestThread = wzThreadCreate(urlRequestThreadFunc, nullptr);
		wzThreadStart(urlRequestThread);
	}
}

void urlRequestShutdown()
{
	if (urlRequestThread)
	{
		// Signal the path finding thread to quit
		wzMutexLock(urlRequestMutex);
		urlRequestQuit = true;
		wzMutexUnlock(urlRequestMutex);
		wzSemaphorePost(urlRequestSemaphore);  // Wake up thread.

		{
			// (it first finishes the requests that wait on shutdown)
			WaitLog waitLog("the URL request thread");
			wzThreadJoin(urlRequestThread);
		}
		urlRequestThread = nullptr;
		wzMutexDestroy(urlRequestMutex);
		urlRequestMutex = nullptr;
		wzSemaphoreDestroy(urlRequestSemaphore);
		urlRequestSemaphore = nullptr;
	}

	kill_locks();

	curl_global_cleanup();
}

#endif // !defined(__EMSCRIPTEN__)
