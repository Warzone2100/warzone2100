/*
	This file is part of Warzone 2100.
	Copyright (C) 1999-2004  Eidos Interactive
	Copyright (C) 2005-2025  Warzone 2100 Project

	Warzone 2100 is free software; you can redistribute it and/or modify
	it under the terms of the GNU General Public License as published by
	the Free Software Foundation; either version 2 of the License, or
	(at your option) any later version.

	Warzone 2100 is distributed in the hope that it will be useful,
	but WITHOUT ANY WARRANTY; without even the implied warranty of
	MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE. See the
	GNU General Public License for more details.

	You should have received a copy of the GNU General Public License
	along with Warzone 2100; if not, write to the Free Software
	Foundation, Inc., 51 Franklin St, Fifth Floor, Boston, MA 02110-1301 USA
*/
/**
 * @file seqdisp.c
 *
 * Functions for the display of the Escape Sequences (FMV).
 *
 */

#include "lib/framework/frame.h"

#include <array>
#include <sstream>
#include <string.h>
#include <physfs.h>

#include "lib/framework/file.h"
#include "lib/framework/stdio_ext.h"
#include "lib/framework/wzapp.h"
#include "lib/ivis_opengl/piemode.h"
#include "lib/ivis_opengl/screen.h"
#include "lib/ivis_opengl/piepalette.h"
#include "lib/sequence/sequence.h"
#include "lib/sequence/video_decoder.h"
#include "lib/sequence/video_edits.h"
#include "lib/sound/audio.h"
#include "lib/sound/cdaudio.h"

#include "seqdisp.h"
#include "seqsubtitles.h"

#include "warzoneconfig.h"
#include "hci.h"//for font
#include "loop.h"
#include "design.h"
#include "wrappers.h"
#include "init.h" // For fileLoadBuffer
#include "urlrequest.h"
#include "urlhelpers.h"

/***************************************************************************/
/*
 *	local Definitions
 */
/***************************************************************************/
constexpr size_t MAX_TEXT_OVERLAYS = 128;
#define SUBTITLE_BOX_MIN 430
#define SUBTITLE_BOX_MAX 480

// NOTE: The original game never had a true fullscreen mode for FMVs on >640x480 screens.
// They would just use double sized videos, and move the text to that area.
// Since we *do* offer fullscreen FMVs, this isn't really needed anymore, depending
// on how we want to handle the text.
static int D_W2 = 0;	// Text width offset
static int D_H2 = 0;	// Text height offset

struct SEQTEXT
{
	char pText[MAX_STR_LENGTH];
	UDWORD x;
	UDWORD y;
	double startTime;
	double endTime;
	bool	bSubtitle;
};

struct SEQLIST
{
	WzString         pSeq;					//name of the sequence to play
	WzString         pAudio;				//name of the wav to play
	bool		bSeqLoop = false;			//loop this sequence
	std::vector<SEQTEXT> aText;				//text data to display for this sequence, at most MAX_TEXT_OVERLAYS lines
	std::shared_ptr<SeqSubtitles> areaSubtitles;	// text in areas of the video, if its subtitle file is a JSON one

	void reset()
	{
		bSeqLoop = false;
		aText.clear();
		areaSubtitles.reset();
		pSeq.clear();
		pAudio.clear();
	}
};
/***************************************************************************/
/*
 *	local Variables
 */
/***************************************************************************/

static bool bAudioPlaying = false;
static bool bHoldSeqForAudio = false;
static bool bSeqSubtitles = true;
static bool bSeqPlaying = false;
static WzString currVideoName;
static WzString currAudioName;
static WzString currFetchName;	// the candidate name currently being downloaded (for progress display)
static std::shared_ptr<VideoProvider> aVideoProvider;
static std::shared_ptr<const WZVideoEditList> aVideoEdits;	// the playing video's edit list, if it has one
static WzString aVideoLanguage;	// the edit-list language whose "own" (language-specific) video is playing (empty = the shared video)
static std::array<SEQLIST, MAX_SEQ_LIST> aSeqList;
static SDWORD currentSeq = -1;
static SDWORD currentPlaySeq = -1;

// local rendered text cache
static std::vector<WzText> wzCachedSeqText;

// the full-screen video's rectangle on screen
static int videoRectX = 0;
static int videoRectY = 0;
static int videoRectWidth = 0;
static int videoRectHeight = 0;

/***************************************************************************/
/*
 *	local ProtoTypes
 */
/***************************************************************************/

enum VIDEO_RESOLUTION
{
	VIDEO_PRESELECTED_RESOLUTION,
	VIDEO_USER_CHOSEN_RESOLUTION,
};

static bool seq_StartFullScreenVideo(const WzString& videoName, const WzString& audioName, VIDEO_RESOLUTION resolution);

class OnDemandVideoDownloader
{
public:
	// Allows queueing requests for video data
	// Returns true if the request was queued (either with the current call or previously)
	// Returns false if an error with a prior request for this video data occurred, or the request cannot be satisfied
	// quietFailure: the file is optional (ex. an edit list), so a failed download is only logged at LOG_VIDEO
	bool requestVideoData(const WzString& videoName, bool quietFailure = false);

	// Obtains a pointer to the video data (if available), queues a download if not (unless an error has occurred previously trying to obtain it - see getVideoDataError)
	std::shared_ptr<const std::vector<char>> getVideoData(const WzString& videoName, bool quietFailure = false);

	uint32_t getVideoDataRequestProgress(const WzString& videoName);

	// Returns whether an error occurred trying to get the video data
	bool getVideoDataError(const WzString& videoName);

	// Cancel video download
	bool cancelDownloadRequest(const WzString& videoName);

	// Clear all cached requests
	void clear();

	// Set base path for requests
	void setBaseURLPath(const WzString& basePath);

	bool hasBaseURLPath() const { return baseURLPath.has_value(); }

private:
	class RequestDetails
	{
	public:
		~RequestDetails()
		{
			if (status == RequestStatus::Pending && requestHandle)
			{
				urlRequestSetCancelFlag(requestHandle);
			}
		}
	public:
		enum class RequestStatus
		{
			Pending,
			Success,
			Failure
		};
		RequestStatus status = RequestStatus::Pending;
		std::shared_ptr<std::vector<char>> responseData;
		uint32_t progressPercentage = 0;
	private:
		AsyncURLRequestHandle requestHandle;
		friend bool OnDemandVideoDownloader::requestVideoData(const WzString& videoName, bool quietFailure);
		friend bool OnDemandVideoDownloader::cancelDownloadRequest(const WzString& videoName);
	};
	std::unordered_map<WzString, std::shared_ptr<RequestDetails>> priorRequests;
	optional<WzString> baseURLPath;
};

static WzString urlEncodeVideoPathComponents(const WzString& partialPath)
{
	// Divide up partialPath into path components (by /)
	auto pathComponents = partialPath.split("/");
	// Then urlEncode each path component, and recombine
	WzString result;
	for (size_t i = 0; i < pathComponents.size(); ++i)
	{
		if (i > 0)
		{
			result.append("/");
		}
		result.append(WzString::fromUtf8(urlEncode(pathComponents[i].toUtf8().c_str())));
	}
	return result;
}

bool OnDemandVideoDownloader::requestVideoData(const WzString& videoName, bool quietFailure)
{
	auto it = priorRequests.find(videoName);
	if (it != priorRequests.end())
	{
		// already requested
		return it->second->status != RequestDetails::RequestStatus::Failure;
	}

	// need to request

	auto requestDetails = std::make_shared<RequestDetails>();
	priorRequests[videoName] = requestDetails;

	if (!baseURLPath.has_value())
	{
		requestDetails->status = RequestDetails::RequestStatus::Failure;
		return false;
	}

	URLDataRequest urlRequest;
	urlRequest.url = baseURLPath.value().toUtf8() + urlEncodeVideoPathComponents(videoName).toUtf8();
	urlRequest.onResponse = [requestDetails, quietFailure](const std::string& url, const HTTPResponseDetails& responseDetails, const std::shared_ptr<MemoryStruct>& data) -> URLRequestHandlingBehavior {
		std::string urlCopy = url;
		long httpStatusCode = responseDetails.httpStatusCode();
		if (httpStatusCode >= 400)
		{
			wzAsyncExecOnMainThread([requestDetails, urlCopy, httpStatusCode, quietFailure]{
				debug(quietFailure ? LOG_VIDEO : LOG_WARNING, "Query for %s returned HTTP status code: %ld", urlCopy.c_str(), httpStatusCode);
				requestDetails->status = RequestDetails::RequestStatus::Failure;
			});
			return URLRequestHandlingBehavior::Done();
		}
		if (httpStatusCode != 200)
		{
			wzAsyncExecOnMainThread([httpStatusCode]{
				debug(LOG_WARNING, "Query for video returned HTTP status code: %ld", httpStatusCode);
			});
		}

		if (!data || data->memory == nullptr || data->size == 0)
		{
			// Invalid data response
			wzAsyncExecOnMainThread([requestDetails, urlCopy, quietFailure]{
				debug(quietFailure ? LOG_VIDEO : LOG_INFO, "Failed to load video: %s (no data)", urlCopy.c_str());
				requestDetails->status = RequestDetails::RequestStatus::Failure;
			});
			return URLRequestHandlingBehavior::Done();
		}

		auto memoryBuffer = std::make_shared<std::vector<char>>((char *)data->memory, ((char*)data->memory) + data->size);
		wzAsyncExecOnMainThread([requestDetails, memoryBuffer, urlCopy]{
			debug(LOG_INFO, "Loaded video: %s", urlCopy.c_str());
			requestDetails->status = RequestDetails::RequestStatus::Success;
			requestDetails->responseData = memoryBuffer;
		});
		return URLRequestHandlingBehavior::Done();
	};
	urlRequest.onFailure = [requestDetails, quietFailure](const std::string& url, URLRequestFailureType type, std::shared_ptr<HTTPResponseDetails> transferDetails) {
		std::string urlCopy = url;
		wzAsyncExecOnMainThread([requestDetails, urlCopy, quietFailure]{
			debug(quietFailure ? LOG_VIDEO : LOG_INFO, "Failed to load video: %s", urlCopy.c_str());
			requestDetails->status = RequestDetails::RequestStatus::Failure;
		});
	};
	urlRequest.progressCallback = [requestDetails](const std::string& url, int64_t dltotal, int64_t dlnow) {
		std::string urlCopy = url;
		uint32_t percentage = 0;
		if (dltotal > 0 && dlnow > 0)
		{
			double ratio = static_cast<double>(std::min(dlnow, dltotal)) / static_cast<double>(dltotal);
			percentage = static_cast<uint32_t>(ratio * 100.0);
		}
		wzAsyncExecOnMainThread([requestDetails, urlCopy, percentage]{
			requestDetails->progressPercentage = percentage;
		});
	};
	urlRequest.maxDownloadSizeLimit = videoName.endsWith(".edits.json") ? 1024 * 1024 : 200 * 1024 * 1024; // response should never be > 200 MB
	auto requestHandle = urlRequestData(urlRequest);
	if (!requestHandle)
	{
		debug(LOG_ERROR, "Failed to request data: %s", urlRequest.url.c_str());
		requestDetails->status = RequestDetails::RequestStatus::Failure;
		return false;
	}

	requestDetails->requestHandle = requestHandle;

	return true;
}

std::shared_ptr<const std::vector<char>> OnDemandVideoDownloader::getVideoData(const WzString& videoName, bool quietFailure)
{
	auto it = priorRequests.find(videoName);
	if (it != priorRequests.end())
	{
		// already requested
		if (it->second->status == RequestDetails::RequestStatus::Success)
		{
			return it->second->responseData;
		}
		else
		{
			return nullptr;
		}
	}

	requestVideoData(videoName, quietFailure);
	return nullptr;
}

uint32_t OnDemandVideoDownloader::getVideoDataRequestProgress(const WzString& videoName)
{
	auto it = priorRequests.find(videoName);
	if (it != priorRequests.end())
	{
		// already requested
		switch (it->second->status)
		{
			case RequestDetails::RequestStatus::Pending:
				return it->second->progressPercentage;
			case RequestDetails::RequestStatus::Success:
				return 100;
			default:
				return 0;
		}
	}
	return 0;
}

bool OnDemandVideoDownloader::getVideoDataError(const WzString& videoName)
{
	auto it = priorRequests.find(videoName);
	if (it != priorRequests.end())
	{
		return it->second->status == RequestDetails::RequestStatus::Failure;
	}
	return false;
}

// Cancel video download request
bool OnDemandVideoDownloader::cancelDownloadRequest(const WzString& videoName)
{
	auto it = priorRequests.find(videoName);
	if (it == priorRequests.end())
	{
		return false;
	}
	if (it->second->requestHandle)
	{
		urlRequestSetCancelFlag(it->second->requestHandle);
	}
	priorRequests.erase(it);
	return true;
}

void OnDemandVideoDownloader::clear()
{
	priorRequests.clear();
}

void OnDemandVideoDownloader::setBaseURLPath(const WzString& basePath)
{
	baseURLPath = basePath;
}

static OnDemandVideoDownloader onDemandVideoProvider;

/***************************************************************************/
/*
 *	Source
 */
/***************************************************************************/

bool seq_hasVideos()
{
	return PHYSFS_exists("sequences/devastation.ogg")
		|| (videoDecoderWebmSupported() && PHYSFS_exists("sequences/devastation.webm"))
		|| onDemandVideoProvider.hasBaseURLPath();
}

void seq_setOnDemandVideoURL(const WzString& videoBaseURL)
{
	onDemandVideoProvider.setBaseURLPath(videoBaseURL);
}

/* Renders a video sequence specified by filename to a buffer*/
bool seq_RenderVideoToBuffer(const WzString &sequenceName, int seqCommand)
{
	static enum
	{
		VIDEO_NOT_PLAYING,
		VIDEO_PLAYING,
		VIDEO_FINISHED,
	} videoPlaying = VIDEO_NOT_PLAYING;
	static enum
	{
		VIDEO_LOOP,
		VIDEO_HOLD_LAST_FRAME,
	} frameHold = VIDEO_LOOP;

	if (seqCommand == SEQUENCE_KILL)
	{
		//stop the movie
		seq_Shutdown();
		bSeqPlaying = false;
		frameHold = VIDEO_LOOP;
		videoPlaying = VIDEO_NOT_PLAYING;
		return true;
	}

	if (!bSeqPlaying && frameHold == VIDEO_LOOP)
	{
		//start the ball rolling

		iV_SetTextColour(WZCOL_TEXT_BRIGHT);

		/* We do *NOT* want to use the user-choosen resolution when we
		 * are doing intelligence videos.
		 */
		videoPlaying = seq_StartFullScreenVideo(sequenceName, WzString(), VIDEO_PRESELECTED_RESOLUTION) ? VIDEO_PLAYING : VIDEO_FINISHED;
		bSeqPlaying = true;
	}

	if (videoPlaying != VIDEO_FINISHED)
	{
		videoPlaying = seq_Update() ? VIDEO_PLAYING : VIDEO_FINISHED;
	}

	if (videoPlaying == VIDEO_FINISHED)
	{
		seq_Shutdown();
		bSeqPlaying = false;
		frameHold = VIDEO_HOLD_LAST_FRAME;
		videoPlaying = VIDEO_NOT_PLAYING;
		return false;
	}

	return true;
}


static void seq_SetUserResolution()
{
	glm::uvec2 video_size;

	switch (war_GetFMVmode())
	{
	case FMV_1X:
		// Native (1x)
		video_size = {320, 240};
		break;

	case FMV_2X:
		// Double (2x)
		video_size = {640, 480};
		break;

	case FMV_FULLSCREEN:
	{
		const auto scaled_width = std::min(screenWidth / 4.0f, screenHeight / 3.0f) * 4.0f;
		video_size = {static_cast<int>(scaled_width), static_cast<int>(scaled_width * 3 / 4.0f)};
		break;
	}

	default:
		ASSERT(!"invalid FMV mode", "Invalid FMV mode: %u", (unsigned int)war_GetFMVmode());
		return;
	}

	const int x = (screenWidth - video_size.x) / 2;
	const int y = (screenHeight - video_size.y) / 2;
	seq_SetDisplaySize(video_size.x, video_size.y, x, y);
	videoRectX = x;
	videoRectY = y;
	videoRectWidth = static_cast<int>(video_size.x);
	videoRectHeight = static_cast<int>(video_size.y);
}

// The list of names to try for a video, in priority order: when this build has
// WebM support, a ".webm" variant of the data-specified name is preferred (so a
// WebM sequences package can be dropped in without touching the data JSON).
static std::vector<WzString> videoNameCandidates(const WzString& videoName)
{
	std::vector<WzString> candidates;
	if (videoDecoderWebmSupported() && videoName.endsWith(".ogg"))
	{
		WzString webmName = videoName;
		webmName.truncate(webmName.length() - 4);
		webmName += ".webm";
		candidates.push_back(std::move(webmName));
	}
	candidates.push_back(videoName);
	return candidates;
}

// The edit list of a WebM video: "<name>.webm" -> "<name>.edits.json" (empty for other videos)
static WzString videoEditListName(const WzString& videoName)
{
	if (!videoName.endsWith(".webm"))
	{
		return WzString();
	}
	WzString editsName = videoName;
	editsName.truncate(editsName.length() - 5);
	return editsName + ".edits.json";
}

static WzString siblingVideoName(const WzString& videoName, const WzString& fileName)
{
	const std::string name = videoName.toUtf8();
	const size_t slash = name.rfind('/');
	return WzString::fromUtf8((slash != std::string::npos) ? name.substr(0, slash + 1) : std::string()) + fileName;
}

// The edit list next to a local WebM video, if there is one
static std::shared_ptr<const WZVideoEditList> loadVideoEdits(const WzString& videoName)
{
	const WzString listName = videoEditListName(videoName);
	if (listName.isEmpty())
	{
		return nullptr;
	}
	const WzString editsName = "sequences/" + listName;
	if (!PHYSFS_exists(editsName.toUtf8().c_str()))
	{
		return nullptr;
	}
	std::vector<char> data;
	if (!loadFileToBufferVector(editsName.toUtf8().c_str(), data, false, false))
	{
		return nullptr;
	}
	return videoEditListParse(data.data(), data.size(), editsName);
}

static bool seqPlayOrQueueFetch(const WzString& videoName, const WzString& audioName)
{
	aVideoProvider.reset();
	aVideoEdits.reset();
	aVideoLanguage.clear();
	currVideoName = videoName;
	currAudioName = audioName;

	const auto candidates = videoNameCandidates(videoName);

	// Try to find local sequences
	PHYSFS_file *fpInfile = nullptr;
	WzString openedName;
	for (const auto& name : candidates)
	{
		WzString aVideoName = WzString("sequences/" + name);
		fpInfile = PHYSFS_openRead(aVideoName.toUtf8().c_str());
		if (fpInfile != nullptr)
		{
			openedName = name;
			break;
		}
	}

	if (fpInfile != nullptr)
	{
		aVideoProvider = makeVideoProvider(fpInfile, openedName);
		aVideoEdits = loadVideoEdits(openedName);

		// the preferred language may have its own video, next to the shared one
		const WZVideoEditTrack *editTrack = aVideoEdits ? aVideoEdits->findTrack(seq_GetPreferredAudioLanguage()) : nullptr;
		if (editTrack && !editTrack->videoName.isEmpty())
		{
			const WzString languageVideoName = siblingVideoName(openedName, editTrack->videoName);
			PHYSFS_file *languageFile = PHYSFS_openRead(("sequences/" + languageVideoName).toUtf8().c_str());
			if (languageFile != nullptr)
			{
				aVideoProvider = makeVideoProvider(languageFile, languageVideoName);
				aVideoLanguage = editTrack->languageCode;
			}
			else
			{
				debug(LOG_WARNING, "unable to open 'sequences/%s' - playing the shared video", languageVideoName.toUtf8().c_str());
			}
		}
	}
	else
	{
		bool isNoVideo = videoName.startsWith("novideo");

		if (!onDemandVideoProvider.hasBaseURLPath() || isNoVideo)
		{
			// no on-demand fallback available - log the failure to open local file
			code_part log_part = LOG_INFO;
			if (isNoVideo)
			{
				// in these special cases, don't clutter the logs with LOG_INFO level events
				log_part = LOG_VIDEO;
			}
			debug(log_part, "unable to open 'sequences/%s' for playback", videoName.toUtf8().c_str());

			seq_Shutdown();
			return false;
		}

		// Try to download video from on-demand provider, walking the candidate list
		// (a failed download of a preferred variant falls back to the next)
		//
		// A WebM video's edit list is requested along with it, and playback waits until the edit list has arrived (or failed).
		// If it names the preferred language's own video, that video is fetched instead (falling back to the shared one on failure).
		std::shared_ptr<const std::vector<char>> videoData;
		WzString fetchedName;
		bool requestPending = false;
		for (const auto& name : candidates)
		{
			std::shared_ptr<const WZVideoEditList> edits;
			bool editsPending = false;
			const WzString editsName = videoEditListName(name);
			if (!editsName.isEmpty())
			{
				auto editsData = onDemandVideoProvider.getVideoData(editsName, true);
				if (editsData)
				{
					edits = videoEditListParse(editsData->data(), editsData->size(), editsName);
				}
				else
				{
					editsPending = !onDemandVideoProvider.getVideoDataError(editsName);
				}
			}

			WzString wantedName = name;
			WzString wantedLanguage;
			const WZVideoEditTrack *editTrack = edits ? edits->findTrack(seq_GetPreferredAudioLanguage()) : nullptr;
			if (editTrack && !editTrack->videoName.isEmpty())
			{
				const WzString languageVideoName = siblingVideoName(name, editTrack->videoName);
				if (!onDemandVideoProvider.getVideoDataError(languageVideoName))
				{
					wantedName = languageVideoName;
					wantedLanguage = editTrack->languageCode;
				}
			}

			videoData = onDemandVideoProvider.getVideoData(wantedName);
			if (videoData && !editsPending)
			{
				fetchedName = wantedName;
				aVideoEdits = edits;
				aVideoLanguage = wantedLanguage;
				break;
			}
			if (videoData || !onDemandVideoProvider.getVideoDataError(wantedName))
			{
				// Request is queued
				// Return true and handle waiting inside seq_UpdateFullScreenVideo
				// (Each later call to seq_UpdateFullScreenVideo will check if still waiting, and then display the download progress before itself kicking off seq_Play once the buffer is ready)
				videoData.reset();
				currFetchName = wantedName;
				requestPending = true;
				break;
			}
			// this candidate failed to download - try the next one
		}
		if (!videoData)
		{
			if (requestPending)
			{
				return true;
			}
			seq_Shutdown();
			return false;
		}

		aVideoProvider = makeVideoProvider(videoData, fetchedName);
	}

	if (!seq_Play(aVideoProvider, aVideoEdits, aVideoLanguage))
	{
		seq_Shutdown();
		return false;
	}

	if (audioName.isEmpty())
	{
		bAudioPlaying = false;
	}
	else
	{
		ASSERT(audioName.isEmpty(), "Unexpected audio stream specified: %s (for video: %s)", audioName.toUtf8().c_str(), videoName.toUtf8().c_str());

		// NOT controlled by sliders for now?
		static const float maxVolume = 1.f;

		WzString aAudioName("sequenceaudio/" + audioName);
		bAudioPlaying = audio_PlayStream(aAudioName.toUtf8().c_str(), maxVolume, nullptr, nullptr) ? true : false;
		ASSERT(bAudioPlaying == true, "unable to initialise sound %s", aAudioName.toUtf8().c_str());
	}

	return true;
}

static bool seqPlayOrQueueFetch_Retry()
{
	return seqPlayOrQueueFetch(currVideoName, currAudioName);
}

//full screenvideo functions
// "audioName" doesn't appear to be used? (seems to always be set to empty string?) // past-due (2022)
static bool seq_StartFullScreenVideo(const WzString& videoName, const WzString& audioName, VIDEO_RESOLUTION resolution)
{
	bHoldSeqForAudio = false;
	iV_SetTextColour(WZCOL_TEXT_BRIGHT);

	if (resolution == VIDEO_USER_CHOSEN_RESOLUTION)
	{
		// set the dimensions to show full screen or native or ...
		seq_SetUserResolution();
	}

	// We do not want to enter loop_SetVideoPlaybackMode() when we are doing intelligence videos.
	const bool enterVideoMode = (resolution == VIDEO_USER_CHOSEN_RESOLUTION) && (loop_GetVideoMode() == 0);

	// Silence the music *before* opening the video:
	// - opening can take enough time when parsing large files that the music could later cut off abruptly with an audible click
	if (enterVideoMode)
	{
		cdAudio_Pause();
	}

	if (!seqPlayOrQueueFetch(videoName, audioName))
	{
		if (enterVideoMode)
		{
			cdAudio_Resume();
		}
		return false;
	}

	if (enterVideoMode)
	{
		//start video mode
		loop_SetVideoPlaybackMode();
		iV_SetTextColour(WZCOL_TEXT_BRIGHT);
	}

	return true;
}

void update_user_resolution()
{
	static glm::uvec2 previousScreenResolution = {0, 0};
	if (previousScreenResolution.x != screenWidth || previousScreenResolution.y != screenHeight)
	{
		seq_SetUserResolution();
		previousScreenResolution = {screenWidth, screenHeight};
	}
}

bool seq_UpdateFullScreenVideo()
{
	update_user_resolution();

	if (!aVideoProvider)
	{
		// request has been queued
		// try again and see if it's available
		if (!seqPlayOrQueueFetch_Retry())
		{
			return false;
		}

		if (!aVideoProvider)
		{
			// still don't have the video data yet, but it's being fetched
			// display loading message
			if (wzCachedSeqText.size() < 2)
			{
				wzCachedSeqText.resize(2);
			}
			wzCachedSeqText[0].setText(WzString::format("%s (%" PRIu32 "%%)...", _("Loading video"), onDemandVideoProvider.getVideoDataRequestProgress(currFetchName)), font_scaled);
			wzCachedSeqText[0].render((pie_GetVideoBufferWidth() - wzCachedSeqText[0].width()) / 2, (pie_GetVideoBufferHeight() - wzCachedSeqText[0].height()) / 2, WZCOL_WHITE);
			return true;
		}

		// otherwise, we have the data - continue
	}

	bool bMoreThanOneSequenceLine = false;
	bool stillPlaying;

	unsigned int subMin = SUBTITLE_BOX_MAX + D_H2;
	unsigned int subMax = SUBTITLE_BOX_MIN + D_H2;

	//get any text lines over bottom of the video
	double frameTime = seq_GetFrameTime();
	for (const SEQTEXT &seqtext : aSeqList[currentPlaySeq].aText)
	{
		if (seqtext.pText[0] != '\0')
		{
			if (seqtext.bSubtitle)
			{
				if (((frameTime >= seqtext.startTime) && (frameTime <= seqtext.endTime)) ||
				    aSeqList[currentPlaySeq].bSeqLoop) //if its a looped video always draw the text
				{
					if (subMin > seqtext.y && seqtext.y > SUBTITLE_BOX_MIN)
					{
						subMin = seqtext.y;
					}
					if (subMax < seqtext.y)
					{
						subMax = seqtext.y;
					}
				}
			}
		}
	}

	subMin -= D_H2;//adjust video window here because text is already ofset for big screens
	subMax -= D_H2;

	if (subMin < SUBTITLE_BOX_MIN)
	{
		subMin = SUBTITLE_BOX_MIN;
	}
	if (subMax > SUBTITLE_BOX_MAX)
	{
		subMax = SUBTITLE_BOX_MAX;
	}

	if (subMax > subMin)
	{
		bMoreThanOneSequenceLine = true;
	}

	//call sequence player to download last frame
	stillPlaying = seq_Update();
	//print any text over the video
	frameTime = seq_GetFrameTime();

	for (size_t i = 0; i < aSeqList[currentPlaySeq].aText.size(); i++)
	{
		SEQTEXT currentText = aSeqList[currentPlaySeq].aText[i];
		if (currentText.pText[0] != '\0')
		{
			if (((frameTime >= currentText.startTime) && (frameTime <= currentText.endTime)) ||
			    (aSeqList[currentPlaySeq].bSeqLoop)) //if its a looped video always draw the text
			{
				if (i >= wzCachedSeqText.size())
				{
					wzCachedSeqText.resize(i + 1);
				}
				if (bMoreThanOneSequenceLine)
				{
					currentText.x = 20 + D_W2;
				}
				wzCachedSeqText[i].setText(&(currentText.pText[0]), font_scaled);
				wzCachedSeqText[i].render(currentText.x - 1, currentText.y - 1, WZCOL_GREY);
				wzCachedSeqText[i].render(currentText.x - 1, currentText.y + 1, WZCOL_GREY);
				wzCachedSeqText[i].render(currentText.x + 1, currentText.y - 1, WZCOL_GREY);
				wzCachedSeqText[i].render(currentText.x + 1, currentText.y + 1, WZCOL_GREY);
				wzCachedSeqText[i].render(currentText.x, currentText.y, WZCOL_WHITE);
			}
		}
	}
	if (aSeqList[currentPlaySeq].areaSubtitles)
	{
		seqSubtitles_Draw(*aSeqList[currentPlaySeq].areaSubtitles, frameTime, bSeqSubtitles, videoRectX, videoRectY, videoRectWidth, videoRectHeight);
	}
	if (!stillPlaying || bHoldSeqForAudio)
	{
		if (bAudioPlaying)
		{
			if (aSeqList[currentPlaySeq].bSeqLoop)
			{
				seq_Shutdown();

				if (!seq_Play(aVideoProvider, aVideoEdits, aVideoLanguage))
				{
					bHoldSeqForAudio = true;
				}
			}
			else
			{
				bHoldSeqForAudio = true;
			}
			return true;//should hold the video
		}
		else
		{
			return false;//should terminate the video
		}
	}

	return true;
}

void seqReleaseAll()
{
	seq_Shutdown();
	aVideoProvider.reset();
	aVideoEdits.reset();
	aVideoLanguage.clear();
	wzCachedSeqText.clear();
	seqSubtitles_ReleaseLayout();
}

bool seq_StopFullScreenVideo()
{
	if (!seq_AnySeqLeft())
	{
		loop_ClearVideoPlaybackMode();
	}

	onDemandVideoProvider.cancelDownloadRequest(currVideoName);
	onDemandVideoProvider.cancelDownloadRequest(currFetchName);	// differs for a translated video

	seq_Shutdown();

	aVideoProvider.reset();
	aVideoEdits.reset();
	aVideoLanguage.clear();
	wzCachedSeqText.clear();
	seqSubtitles_ReleaseLayout();

	return true;
}

// add a string at x,y or add string below last line if x and y are 0
bool seq_AddTextForVideo(const char *pText, SDWORD xOffset, SDWORD yOffset, double startTime, double endTime, SEQ_TEXT_POSITIONING textJustification)
{
	static SDWORD lastX;

	ASSERT_OR_RETURN(false, currentSeq >= 0 && currentSeq < static_cast<SDWORD>(MAX_SEQ_LIST), "No sequence to add text to");
	SEQLIST &seq = aSeqList[currentSeq];
	auto isContinuationByte = [pText](size_t i) { return (static_cast<unsigned char>(pText[i]) & 0xC0) == 0x80; };

	while (seq.aText.size() < MAX_TEXT_OVERLAYS)
	{
		// make sure we take xOffset into account, we don't always start at 0
		const unsigned int buffer_width = pie_GetVideoBufferWidth() - xOffset;
		const size_t sourceLength = strlen(pText);
		size_t currentLength = sourceLength;
		size_t separatorLength = 1;

		//if the string is bigger than the buffer get the last end of the last fullword in the buffer
		if (currentLength >= MAX_STR_LENGTH)
		{
			currentLength = MAX_STR_LENGTH - 1;
			//get end of the last word
			while ((pText[currentLength] != ' ') && (currentLength > 0))
			{
				currentLength--;
			}
		}
		std::string line(pText, currentLength);

		//check the string is shortenough to print
		//if not take a word of the end and try again
		while ((currentLength > 0) && iV_GetTextWidth(line.c_str(), font_scaled) > buffer_width)
		{
			currentLength--;
			while ((pText[currentLength] != ' ') && (currentLength > 0))
			{
				currentLength--;
			}
			line.resize(currentLength);
		}

		if (currentLength == 0 && sourceLength > 0)
		{
			size_t minLength = 1;
			while (minLength < sourceLength && isContinuationByte(minLength))
			{
				minLength++;
			}
			currentLength = std::max<size_t>(std::min<size_t>(sourceLength, MAX_STR_LENGTH - 1), minLength);
			while (currentLength > minLength && isContinuationByte(currentLength))
			{
				currentLength--;
			}
			line.assign(pText, currentLength);
			while (currentLength > minLength && iV_GetTextWidth(line.c_str(), font_scaled) > buffer_width)
			{
				do
				{
					currentLength--;
				} while (currentLength > minLength && isContinuationByte(currentLength));
				line.resize(currentLength);
			}
			separatorLength = 0;
		}

		seq.aText.emplace_back();
		SEQTEXT &entry = seq.aText.back();
		sstrcpy(entry.pText, line.c_str());

		//check if x and y are 0 and put text on next line
		if (((xOffset == 0) && (yOffset == 0)) && (currentLength > 0))
		{
			entry.x = lastX;
			entry.y = ((seq.aText.size() > 1) ? seq.aText[seq.aText.size() - 2].y : D_H2) + iV_GetTextLineSize(font_scaled);
		}
		else
		{
			entry.x = xOffset + D_W2;
			entry.y = yOffset + D_H2;
		}
		lastX = entry.x;

		const int MIN_JUSTIFICATION = 40;
		const int justification = buffer_width - iV_GetTextWidth(line.c_str(), font_scaled);
		if (textJustification == SEQ_TEXT_JUSTIFY && currentLength == sourceLength && justification > MIN_JUSTIFICATION)
		{
			entry.x += (justification / 2);
		}

		//set start and finish times for the objects
		entry.startTime = startTime;
		entry.endTime = endTime;
		entry.bSubtitle = textJustification;

		if (currentLength >= sourceLength)
		{
			return true;
		}

		// put the rest on the next line
		pText += currentLength + separatorLength;
		xOffset = 0;
		yOffset = 0;
		if (textJustification == SEQ_TEXT_JUSTIFY)
		{
			textJustification = SEQ_TEXT_POSITION;
		}
	}
	return false;
}

static bool seq_AddTextFromFile(const char *pTextName, SEQ_TEXT_POSITIONING textJustification)
{
	char aTextName[MAX_STR_LENGTH];
	char *pTextBuffer;
	UDWORD fileSize;
	SDWORD xOffset, yOffset;
	double startTime, endTime;

	// NOTE: The original game never had a fullscreen mode for FMVs on >640x480 screens.
	// They would just use double sized videos, and move the text to that area.
	// We just use the full screen for text right now, instead of using offsets.
	// However, depending on reaction, we may use the old style again.
	D_H2 = 0;				//( pie_GetVideoBufferHeight()- 480)/2;
	D_W2 = 0;				//( pie_GetVideoBufferWidth() - 640)/2;
	ssprintf(aTextName, "sequenceaudio/%s", pTextName);

	if (loadFileToBufferNoError(aTextName, fileLoadBuffer, FILE_LOAD_BUFFER_SIZE, &fileSize) == false)  //Did I mention this is lame? -Q
	{
		return false;
	}

	pTextBuffer = fileLoadBuffer;
	std::istringstream stream(pTextBuffer);
	stream.imbue(std::locale::classic());
	std::string pCurrentLine;

	while (std::getline(stream, pCurrentLine, '\n'))
	{
		if (!pCurrentLine.empty() && pCurrentLine[0] != '/')
		{
			std::istringstream lineStream(pCurrentLine);
			lineStream.imbue(std::locale::classic());
			if (lineStream >> xOffset >> yOffset >> startTime >> endTime)
			{
				// Since all the positioning was hardcoded to specific values, we now calculate the
				// ratio of our screen, compared to what the game expects and multiply that to x, y.
				// This makes the text always take up the full screen, instead of original style.
				xOffset = static_cast<SDWORD>((double)pie_GetVideoBufferWidth() / 640. * (double)xOffset);
				yOffset = static_cast<SDWORD>((double)pie_GetVideoBufferHeight() / 480. * (double)yOffset);
				//get the text
				size_t firstQuote = pCurrentLine.find('"');
				size_t lastQuote = pCurrentLine.rfind('"');

				ASSERT(firstQuote != std::string::npos && lastQuote != std::string::npos && firstQuote < lastQuote, "error parsing text file");
				if (firstQuote != std::string::npos && lastQuote != std::string::npos && firstQuote < lastQuote)
				{
					std::string text = pCurrentLine.substr(firstQuote + 1, lastQuote - firstQuote - 1);
					seq_AddTextForVideo(_(text.c_str()), xOffset, yOffset, startTime, endTime, textJustification);
				}
			}
		}
	}
	return true;
}

//clear the sequence list
void seq_ClearSeqList()
{
	currentSeq = -1;
	currentPlaySeq = -1;
	seqSubtitles_ReleaseLayout();
	for (SEQLIST &seq : aSeqList)
	{
		seq.reset();
	}
	onDemandVideoProvider.clear();
}

//add a sequence to the list to be played
bool seq_AddSeqToList(const WzString &pSeqName, const WzString &audioName, const char *pTextName, bool bLoop, const WzString &subtitleName)
{
	ASSERT_OR_RETURN(false, currentSeq + 1 < static_cast<SDWORD>(MAX_SEQ_LIST), "too many sequences");
	currentSeq++;

	if (onDemandVideoProvider.hasBaseURLPath())
	{
		onDemandVideoProvider.requestVideoData(pSeqName);
	}

	//OK so add it to the list
	aSeqList[currentSeq].pSeq = pSeqName;
	aSeqList[currentSeq].pAudio = audioName;
	aSeqList[currentSeq].bSeqLoop = bLoop;
	if (pTextName != nullptr)
	{
		// Ordinary text shouldn't be justified
		seq_AddTextFromFile(pTextName, SEQ_TEXT_POSITION);
	}

	// The subtitle file: named, or the video's name with .json (if present) or .txt. A JSON file is loaded
	// whatever the subtitles setting (its areas can always show), a text file only with subtitles on.
	WzString subtitleFile = subtitleName;
	if (subtitleFile.isEmpty())
	{
		std::string baseName = pSeqName.toUtf8();
		const size_t extension = baseName.rfind('.');
		if (extension != std::string::npos)
		{
			baseName.resize(extension);
		}
		const bool haveJson = PHYSFS_exists(("sequenceaudio/" + baseName + ".json").c_str());
		subtitleFile = WzString::fromUtf8(baseName + (haveJson ? ".json" : ".txt"));
	}
	if (subtitleFile.endsWith(".json"))
	{
		aSeqList[currentSeq].areaSubtitles = seqSubtitles_Load(subtitleFile);
	}
	else if (bSeqSubtitles)
	{
		// Subtitles should be center justified
		seq_AddTextFromFile(subtitleFile.toUtf8().c_str(), SEQ_TEXT_JUSTIFY);
	}
	return true;
}

/*checks to see if there are any sequences left in the list to play*/
bool seq_AnySeqLeft()
{
	int nextSeq = currentPlaySeq + 1;

	//check haven't reached end
	if (nextSeq >= static_cast<int>(MAX_SEQ_LIST))
	{
		return false;
	}
	return !aSeqList[nextSeq].pSeq.isEmpty();
}

bool seq_StartNextFullScreenVideo()
{
	bool	bPlayedOK;

	currentPlaySeq++;
	if (currentPlaySeq >= static_cast<SDWORD>(MAX_SEQ_LIST))
	{
		bPlayedOK = false;
	}
	else
	{
		bPlayedOK = seq_StartFullScreenVideo(aSeqList[currentPlaySeq].pSeq, aSeqList[currentPlaySeq].pAudio, VIDEO_USER_CHOSEN_RESOLUTION);
	}

	if (bPlayedOK == false)
	{
		//don't do the callback if we're playing the win/lose video
		if (getScriptWinLoseVideo())
		{
			displayGameOver(getScriptWinLoseVideo() == PLAY_WIN, false);
		}
	}

	return bPlayedOK;
}


void seq_SetSubtitles(bool bNewState)
{
	bSeqSubtitles = bNewState;
}

bool seq_GetSubtitles()
{
	return bSeqSubtitles;
}
