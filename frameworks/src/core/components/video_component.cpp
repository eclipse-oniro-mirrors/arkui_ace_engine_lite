/*
 * Copyright (c) 2020-2021 Huawei Device Co., Ltd.
 * Licensed under the Apache License, Version 2.0 (the "License");
 * you may not use this file except in compliance with the License.
 * You may obtain a copy of the License at
 *
 *     http://www.apache.org/licenses/LICENSE-2.0
 *
 * Unless required by applicable law or agreed to in writing, software
 * distributed under the License is distributed on an "AS IS" BASIS,
 * WITHOUT WARRANTIES OR CONDITIONS OF ANY KIND, either express or implied.
 * See the License for the specific language governing permissions and
 * limitations under the License.
 */
#include "acelite_config.h"
#if (FEATURE_COMPONENT_VIDEO == 1)
#include "video_component.h"
#include "ace_log.h"
#include "key_parser.h"
#include "keys.h"

#if (FEATURE_UPDATE_VIDEO_PROGRESS_ASYNC == 1)
#include <sys/prctl.h>
#include "ace_ability.h"
#endif // FEATURE_UPDATE_VIDEO_PROGRESS_ASYNC

namespace OHOS {
namespace ACELite {
// setCurrentTime accepts an optional seekMode string as its second argument
static constexpr jerry_length_t SET_CURRENT_TIME_ARGS_WITH_SEEK_MODE = 2;

const char * const VideoComponent::FUNC_START = "start";
const char * const VideoComponent::FUNC_PAUSE = "pause";
const char * const VideoComponent::FUNC_SET_CURRENT_TIME = "setCurrentTime";
const char * const VideoComponent::FUNC_SET_Volume = "setVolume";
const char * const VideoComponent::FUNC_SET_LOOP = "setLoop";
const char * const VideoComponent::FUNC_GET_DURATION = "getDuration";
const char * const VideoComponent::FUNC_GET_CURRENT_TIME = "getCurrentTime";
List<Component *> VideoComponent::componentNodes_;

#if (FEATURE_UPDATE_VIDEO_PROGRESS_ASYNC == 1)
pthread_mutex_t VideoComponent::updateLock_ = PTHREAD_MUTEX_INITIALIZER;
pthread_cond_t VideoComponent::updateCondition_ = PTHREAD_COND_INITIALIZER;
#endif // FEATURE_UPDATE_VIDEO_PROGRESS_ASYN

VideoComponent::VideoComponent(jerry_value_t options, jerry_value_t children, AppStyleManager *styleManager)
    : Component(options, children, styleManager),
      videoSourceUrl_(nullptr),
      videoView_(nullptr),
      videoEventListener_(nullptr),
      videoSliderListener_(nullptr),
      videoPlayImageClickListener_(nullptr),
      autoPlay_(false),
      videoMuted_(false),
      isPlaying_(false),
      isReleasing_(false),
      isUpdatingHandlerQuited_(true),
      showFirstFrame_(false),
      loopFlag_(false)
{
    SetComponentName(K_VIDEO);
    RegisterNativeFunctions();
}

void VideoComponent::RegisterNativeFunctions()
{
    RegisterNamedFunction(FUNC_START, Start);
    RegisterNamedFunction(FUNC_PAUSE, Pause);
    RegisterNamedFunction(FUNC_SET_CURRENT_TIME, SetCurrentTime);
    RegisterNamedFunction(FUNC_SET_Volume, SetVolume);
    RegisterNamedFunction(FUNC_SET_LOOP, SetLoop);
    RegisterNamedFunction(FUNC_GET_DURATION, GetDuration);
    RegisterNamedFunction(FUNC_GET_CURRENT_TIME, GetCurrentTime);
}

void VideoComponent::UpdatePlayImageInfo(bool playFlag)
{
    PanelView* panelView = const_cast<PanelView *>(videoView_->GetPanelView());
    if (panelView == nullptr) {
        HILOG_ERROR(HILOG_MODULE_ACE, "video panel get panelview is nullptr");
        return;
    }
    UIImageView *playImageView = const_cast<UIImageView *>(panelView->GetVideoPlayImage());
    if (playImageView == nullptr) {
        HILOG_ERROR(HILOG_MODULE_ACE, "video panel get play image view is nullptr");
        return;
    }
    const ImageInfo* imageSrc = playFlag ? GetVideoPlayImageOffInfo() : GetVideoPlayImageOnInfo();
    playImageView->SetSrc(imageSrc);
    if (videoPlayImageClickListener_ == nullptr) {
        HILOG_ERROR(HILOG_MODULE_ACE, "video panel get image click listener is nullptr");
        return;
    }
    videoPlayImageClickListener_->setVideoPlayImageClickStatus(playFlag);
}

JSValue VideoComponent::Start(const jerry_value_t func,
                              const jerry_value_t context,
                              const jerry_value_t args[],
                              const jerry_length_t argsNum)
{
    VideoView *nativeVideo = reinterpret_cast<VideoView *>(ComponentUtils::GetViewFromBindingObject(context));
    if (nativeVideo == nullptr) {
        return UNDEFINED;
    }
    VideoComponent *videoComponent
        = reinterpret_cast<VideoComponent *>(ComponentUtils::GetComponentFromBindingObject(context));
    if (videoComponent == nullptr) {
        return UNDEFINED;
    }
    if ((nativeVideo->Play()) != 0) {
        HILOG_WARN(HILOG_MODULE_ACE, "Play failed, try to recreate player");
        /* this click handler runs inside the ui_lite input task - a live
         * TaskManager::TaskHandler execution: an inline forced render
         * would be reentrant (silently skipped by the isHandlerRunning_
         * guard) and blocking here would starve the render pump. Defer
         * the recreate into a top-level task whose head renders the
         * poster cover before the teardown closes the VO video layer */
        PostVideoEventToUITask([nativeVideo, videoComponent]() {
            RecreatePlayerOnUITask(nativeVideo, videoComponent);
        });
        return UNDEFINED;
    }
    videoComponent->UpdatePlayImageInfo(true);
    HILOG_DEBUG(HILOG_MODULE_ACE, "nativeVideo Start");
    return UNDEFINED;
}

void VideoComponent::RecreatePlayerOnUITask(VideoView *nativeVideo, VideoComponent *videoComponent)
{
    if (!ContainComponentNode(videoComponent)) {
        return; // component already released
    }
    nativeVideo->ShowPosterSynchronously();
    if (!nativeVideo->RecreatePlayer()) {
        HILOG_ERROR(HILOG_MODULE_ACE, "call VideoComponent::Start failed");
        videoComponent->HandlePlaybackStartFailure();
        return;
    }
    if (nativeVideo->Play() != 0) {
        HILOG_ERROR(HILOG_MODULE_ACE, "call VideoComponent::Start failed after recreate");
        videoComponent->HandlePlaybackStartFailure();
        return;
    }
    videoComponent->UpdatePlayImageInfo(true);
}

JSValue VideoComponent::Pause(const jerry_value_t func,
                              const jerry_value_t context,
                              const jerry_value_t args[],
                              const jerry_length_t argsNum)
{
    VideoView *nativeVideo = reinterpret_cast<VideoView *>(ComponentUtils::GetViewFromBindingObject(context));
    if (nativeVideo == nullptr) {
        return UNDEFINED;
    }
    VideoComponent *videoComponent =
        reinterpret_cast<VideoComponent *>(ComponentUtils::GetComponentFromBindingObject(context));
    if (videoComponent == nullptr) {
        return UNDEFINED;
    }
    if ((nativeVideo->Pause()) != 0) {
        HILOG_ERROR(HILOG_MODULE_ACE, "call VideoComponent::Pause failed");
        return UNDEFINED;
    }
    // update panel info
    videoComponent->UpdatePlayImageInfo(false);
    return UNDEFINED;
}

JSValue VideoComponent::SetCurrentTime(const jerry_value_t func,
                                       const jerry_value_t context,
                                       const jerry_value_t args[],
                                       const jerry_length_t argsNum)
{
    VideoView *nativeVideo = reinterpret_cast<VideoView *>(ComponentUtils::GetViewFromBindingObject(context));
    if (nativeVideo == nullptr || argsNum < 1) {
        return UNDEFINED;
    }
    int16_t currentTime = IntegerOf(args[0]);
    if (argsNum >= SET_CURRENT_TIME_ARGS_WITH_SEEK_MODE) {
        uint16_t seekModeLen = 0;
        char *seekModeStr = MallocStringOf(args[1], &seekModeLen);
        if (seekModeStr != nullptr) {
            int32_t seekMode = Media::PLAYER_SEEK_CLOSEST_SYNC;
            if (strcmp(seekModeStr, "previousKeyframe") == 0) {
                seekMode = Media::PLAYER_SEEK_PREVIOUS_SYNC;
            } else if (strcmp(seekModeStr, "nextKeyframe") == 0) {
                seekMode = Media::PLAYER_SEEK_NEXT_SYNC;
            } else if (strcmp(seekModeStr, "closestKeyframe") == 0) {
                seekMode = Media::PLAYER_SEEK_CLOSEST_SYNC;
            } else if (strcmp(seekModeStr, "accurate") == 0) {
                seekMode = Media::PLAYER_SEEK_CLOSEST;
            }
            ACE_FREE(seekModeStr);
            if (nativeVideo->SeekTo(currentTime * PanelView::MILLIONS_PER_SECOND, seekMode) != 0) {
                HILOG_ERROR(HILOG_MODULE_ACE, "call VideoComponent::SetCurrentTime with seekMode failed");
            }
            nativeVideo->UpdatePanelTimeText(true);
            return UNDEFINED;
        }
    }
    if (nativeVideo->SeekTo(currentTime * PanelView::MILLIONS_PER_SECOND) != 0) {
        HILOG_ERROR(HILOG_MODULE_ACE, "call VideoComponent::SetCurrentTime failed");
        return UNDEFINED;
    }
    nativeVideo->UpdatePanelTimeText(true);
    return UNDEFINED;
}

JSValue VideoComponent::SetVolume(const jerry_value_t func,
                                  const jerry_value_t context,
                                  const jerry_value_t args[],
                                  const jerry_length_t argsNum)
{
    VideoView *nativeVideo = reinterpret_cast<VideoView *>(ComponentUtils::GetViewFromBindingObject(context));
    if (nativeVideo != nullptr && argsNum == 1) {
        int16_t volumeValue = IntegerOf(args[0]);
        if ((nativeVideo->SetVolume(volumeValue)) != 0) {
            HILOG_ERROR(HILOG_MODULE_ACE, "call VideoComponent::SetVolume failed");
            return UNDEFINED;
        }
    }
    return UNDEFINED;
}

JSValue VideoComponent::SetLoop(const jerry_value_t func,
                                const jerry_value_t context,
                                const jerry_value_t args[],
                                const jerry_length_t argsNum)
{
    VideoView *nativeVideo = reinterpret_cast<VideoView *>(ComponentUtils::GetViewFromBindingObject(context));
    VideoComponent *videoComponent = reinterpret_cast<VideoComponent *>(
        ComponentUtils::GetComponentFromBindingObject(context));
    if (nativeVideo == nullptr || videoComponent == nullptr || argsNum < 1) {
        HILOG_ERROR(HILOG_MODULE_ACE, "call VideoComponent::SetLoop failed");
        return UNDEFINED;
    }
    bool loop = BoolOf(args[0]);
    /* keep the component flag in sync so the polling completion detection and
     * the RecreatePlayer flow follow the latest loop state */
    videoComponent->loopFlag_ = loop;
    nativeVideo->SetLoopFlag(loop);
    /* apply at once so the change takes effect during playback; the call is
     * harmlessly rejected while stopped/idle and re-applied by Prepare() */
    Media::Player *player = const_cast<Media::Player *>(nativeVideo->GetPlayer());
    if (player != nullptr) {
        player->EnableSingleLooping(loop);
    }
    HILOG_INFO(HILOG_MODULE_ACE, "VideoComponent::SetLoop %{public}d", static_cast<int32_t>(loop));
    return UNDEFINED;
}

JSValue VideoComponent::GetDuration(const jerry_value_t func,
                                    const jerry_value_t context,
                                    const jerry_value_t args[],
                                    const jerry_length_t argsNum)
{
    VideoView *nativeVideo = reinterpret_cast<VideoView *>(ComponentUtils::GetViewFromBindingObject(context));
    if (nativeVideo != nullptr) {
        int64_t duration = 0;
        nativeVideo->GetDuration(duration);
        return jerry_create_number(duration / PanelView::MILLIONS_PER_SECOND);
    }
    return jerry_create_number(0);
}

JSValue VideoComponent::GetCurrentTime(const jerry_value_t func,
                                       const jerry_value_t context,
                                       const jerry_value_t args[],
                                       const jerry_length_t argsNum)
{
    VideoView *nativeVideo = reinterpret_cast<VideoView *>(ComponentUtils::GetViewFromBindingObject(context));
    if (nativeVideo != nullptr) {
        int64_t position = 0;
        nativeVideo->GetCurrentPosition(position);
        return jerry_create_number(position / PanelView::MILLIONS_PER_SECOND);
    }
    return jerry_create_number(0);
}

bool VideoComponent::CreateNativeViews()
{
    videoView_ = new VideoView();
    if (videoView_ == nullptr) {
        HILOG_ERROR(HILOG_MODULE_ACE, "VideoComponent: create VideoView object failed!");
        return false;
    }
    videoView_->SetOwnerComponent(this);
    videoView_->SetPlayStateCallback(this);
    if (!videoView_->CreateVideoView()) {
        return false;
    }
    videoView_->SetTouchable(true);
    /* the progress-band drag needs the view to be draggable: the input
     * manager only delivers DragEvents to a pressed view that is draggable
     * (GetDraggableView walks up from the press target), otherwise the
     * moves are dropped and the drag never starts */
    videoView_->SetDraggable(true);
    videoSliderListener_ = new VideoSliderEventListener(videoView_);
    if (videoSliderListener_ == nullptr) {
        HILOG_ERROR(HILOG_MODULE_ACE, "create videoSliderListener_ event failed");
        return false;
    }
    videoPlayImageClickListener_ = new VideoPlayImageOnClickListener(videoView_);
    if (videoPlayImageClickListener_ == nullptr) {
        HILOG_ERROR(HILOG_MODULE_ACE, "create video slider listener failed");
        return false;
    }
    videoEventListener_ = std::make_shared<VideoEventListener>(videoView_, videoPlayImageClickListener_, this);
    if (videoEventListener_ == nullptr) {
        HILOG_ERROR(HILOG_MODULE_ACE, "VideoComponent: create videoEventListener_ failed!");
        return false;
    }
    if (!RegisterVideoEventListener()) {
        return false;
    }
    AddComponentNode(this);
    return PrepareProgressUpdatingThread();
}

void VideoComponent::ReleaseNativeViews()
{
    RemoveComponentNode(this);
    SetComponentReleasingFlag(true);
    /* Bounded wait for the progress thread to exit: poll every 20 ms
     * (usleep takes microseconds), at most 500 iterations = 10 s cap; on
     * timeout log and continue the release. If the thread was never
     * created (early failure in CreateNativeViews) the quit flag starts
     * true and the wait is skipped entirely. */
    pthread_cond_signal(&updateCondition_);
    const uint16_t waitThreadDestroyTime = 20000;
    const uint16_t maxWaitIterations = 500;  /* 20 ms x 500 = 10 s cap */
    uint16_t waited = 0;
    while (!isUpdatingHandlerQuited_ && (waited < maxWaitIterations)) {
        usleep(waitThreadDestroyTime);
        waited++;
    }
    if (!isUpdatingHandlerQuited_) {
        HILOG_ERROR(HILOG_MODULE_ACE, "update thread did not exit in 10s, continuing release");
    }
    ACE_DELETE(videoView_);
    ACE_DELETE(videoSliderListener_);
    ACE_DELETE(videoPlayImageClickListener_);
    ACE_FREE(videoSourceUrl_);
    SetComponentReleasingFlag(false);
}

UIView *VideoComponent::GetComponentRootView() const
{
    return videoView_;
}

/* Defined out-of-line: the marshalled bodies need the complete VideoComponent
 * (registry guard), which is not yet defined where the listener is declared. */
void VideoEventListener::OnError(int32_t errorType, int32_t errorCode)
{
    ReportPlaybackError(errorType, errorCode);
}

void VideoEventListener::HandleLocalError()
{
    /* errorType 0 marks a locally-detected synchronous failure - the
     * async media callbacks carry real codes, the sync APIs only
     * return non-zero */
    ReportPlaybackError(0, 0);
}

void VideoEventListener::ReportPlaybackError(int32_t errorType, int32_t errorCode)
{
    if (video_ == nullptr) {
        return;
    }
    /* EVERYTHING jerry-related is marshalled to the UI thread — including the
     * is_function check and the acquire: the engine is strictly single-
     * threaded and even a "small" foreign-thread call corrupts its reference
     * accounting (on-board fatal evidence: a GENERAL object's count reached
     * 1023, only possible through a concurrent check-then-increment race). */
    PostVideoEventToUITask([this, errorType, errorCode]() {
        if ((owner_ == nullptr) || !VideoComponent::ContainComponentNode(owner_)) {
            return; // component already released
        }
        /* only stop the progress UI when the player really stopped: the
         * closed-source VDEC recovers internally from its VB allocation
         * errors and keeps decoding, an unconditional stop froze the
         * progress bar while the video kept playing */
        const Media::Player* player = video_->GetVideoPlayer();
        if ((player == nullptr) || !(const_cast<Media::Player*>(player)->IsPlaying())) {
            video_->UpdatePlayState(VideoPlayState::STATE_STOPPED);
            ResetStoppedPlayerIcon();
        }
        if (jerry_value_is_function(playErrorFunc_)) {
            jerry_release_value(CallJSFunctionOnRoot(playErrorFunc_, nullptr, 0));
        }
    });
    HILOG_DEBUG(HILOG_MODULE_ACE, "video play errorType = %{public}d, errCode= %{public}d", errorType, errorCode);
}

void VideoEventListener::ResetStoppedPlayerIcon()
{
    /* a really-stopped player must also drop its playing icon, else the
     * panel keeps offering pause on a dead video (the IsPlaying guard
     * in the caller leaves a still-decoding player untouched,
     * mirroring the local completion path) */
    PanelView* panelView = const_cast<PanelView *>(video_->GetPanelView());
    if ((panelView == nullptr) || (playImageListener_ == nullptr)) {
        return;
    }
    UIImageView* playImage = const_cast<UIImageView *>(panelView->GetVideoPlayImage());
    if (playImage == nullptr) {
        return;
    }
    playImage->SetSrc(GetVideoPlayImageOnInfo());
    playImageListener_->setVideoPlayImageClickStatus(false);
    video_->PanelRefreshLayout();
}

void VideoEventListener::OnPlaybackComplete()
{
    // this runs on the IPC binder thread; the completion handling touches both
    // jerry and the panel views — marshal to the UI thread, guarded by the
    // component registry like the pump tasks
    PostVideoEventToUITask([this]() {
        if ((owner_ == nullptr) || !VideoComponent::ContainComponentNode(owner_)) {
            return; // component already released
        }
        HandleLocalPlaybackComplete(false);
    });
}

void VideoEventListener::OnRewindToComplete()
{
    if (video_ == nullptr) {
        return;
    }
    // this runs on the IPC binder thread; the seeked dispatch calls jerry
    // — marshal to the UI thread. The view owns the dispatch (the
    // position-pump path races it on the same pending flag, so the
    // event fires exactly once).
    PostVideoEventToUITask([this]() {
        if ((owner_ == nullptr) || !VideoComponent::ContainComponentNode(owner_)) {
            return; // component already released
        }
        video_->OnRewindToCompleteOnUI();
    });
}

bool VideoComponent::RegisterVideoEventListener()
{
    PanelView* videoPanelView = const_cast<PanelView *>(videoView_->GetPanelView());
    if (videoPanelView == nullptr) {
        return false;
    }

    UISlider *videoSlider = const_cast<UISlider *>(videoPanelView->GetVideoSlider());
    if (videoSlider == nullptr) {
        HILOG_ERROR(HILOG_MODULE_ACE, "create get video slider failed");
        return false;
    }
    videoSlider->SetSliderEventListener(videoSliderListener_);
    videoSlider->SetOnClickListener(videoSliderListener_);
    videoSlider->SetTouchable(true);
    videoSlider->SetDraggable(true);

    UIView *videoPlayImageClickArea = const_cast<UIView *>(videoPanelView->GetVideoPlayImageClickArea());
    if (videoPlayImageClickArea == nullptr) {
        HILOG_ERROR(HILOG_MODULE_ACE, "create get video play image failed");
        return false;
    }
    videoPlayImageClickArea->SetOnClickListener(videoPlayImageClickListener_);
    videoPlayImageClickArea->SetTouchable(true);

    UIView *videoMutedImageClickArea = const_cast<UIView *>(videoPanelView->GetVideoMutedImageClickArea());
    if (videoMutedImageClickArea == nullptr) {
        HILOG_ERROR(HILOG_MODULE_ACE, "create get video muted image failed");
        return false;
    }
    videoMutedImageClickArea->SetOnClickListener(videoPlayImageClickListener_);
    videoMutedImageClickArea->SetTouchable(true);

    Media::Player *videoPlayer = const_cast<Media::Player *>(videoView_->GetVideoPlayer());
    if (videoPlayer == nullptr) {
        return false;
    }
    videoPlayer->SetPlayerCallback(videoEventListener_);
    videoView_->SetPlayEventListener(videoEventListener_);
    return true;
}

bool VideoComponent::RegisterPrivateEventListener(uint16_t eventTypeId, jerry_value_t funcValue, bool isStopPropagation)
{
    if (videoEventListener_ == nullptr || videoView_ == nullptr || videoSliderListener_ == nullptr) {
        return false;
    }
    switch (eventTypeId) {
        case K_ERROR:
            HILOG_DEBUG(HILOG_MODULE_ACE, "VideoComponent: RegisterListener && bind ERROR callback function");
            videoEventListener_->SetOnErrorFuncName(funcValue);
            break;
        case K_PREPARED:
            HILOG_DEBUG(HILOG_MODULE_ACE, "VideoComponent: RegisterListener && bind PREPARED callback function");
            videoView_->SetPrepareSyncCBFunc(funcValue);
            break;
        case K_START:
            HILOG_DEBUG(HILOG_MODULE_ACE, "VideoComponent: RegisterListener && bind START callback function");
            videoView_->SetStartSyncCBFunc(funcValue);
            break;
        case K_PAUSE:
            HILOG_DEBUG(HILOG_MODULE_ACE, "VideoComponent: RegisterListener && bind PAUSE callback function");
            videoView_->SetPauseSyncCBFunc(funcValue);
            break;
        case K_FINISH:
            HILOG_DEBUG(HILOG_MODULE_ACE, "VideoComponent: RegisterListener && bind FINISH callback function");
            videoEventListener_->SetOnPlayCompleteFuncName(funcValue);
            break;
        case K_SEEKING:
            HILOG_DEBUG(HILOG_MODULE_ACE, "VideoComponent: RegisterListener && bind SEEKING callback function");
            videoSliderListener_->SetOnPlaySeekingFuncName(funcValue);
            break;
        case K_SEEKED:
            HILOG_DEBUG(HILOG_MODULE_ACE, "VideoComponent: RegisterListener && bind SEEKED callback function");
            videoView_->SetPlaySeekedSyncCBFunc(funcValue);
            break;
        case K_TIME_UPDATE:
            HILOG_DEBUG(HILOG_MODULE_ACE, "VideoComponent: RegisterListener && bind TIME_UPDATE callback function");
            videoView_->SetTimeUpdateSyncCBFunc(funcValue);
            break;
        case K_UPDATE:
            HILOG_DEBUG(HILOG_MODULE_ACE, "VideoComponent: RegisterListener && bind UPDATE callback function");
            videoView_->SetTimeUpdateSyncCBFunc(funcValue);
            break;
        default:
            return false;
    }
    return true;
}

bool VideoComponent::SetPrivateAttribute(uint16_t attrKeyId, jerry_value_t attrValue)
{
    switch (attrKeyId) {
        case K_MUTED: {
            SetMuted(attrValue);
            break;
        }
        case K_SRC: {
            SetVideoSource(attrValue);
            break;
        }
        case K_AUTOPLAY: {
            SetVideoAutoPlay(attrValue);
            break;
        }
        case K_CONTROLS: {
            SetVideoControls(attrValue);
            break;
        }
        case K_LOOP: {
            SetVideoLoop(attrValue);
            break;
        }
        case K_POSTER:
        case K_PREVIEW_URI: {
            SetVideoPoster(attrValue);
            break;
        }
        default: {
            return false;
        }
    }
    return true;
}

void VideoComponent::SetMuted(jerry_value_t attrValue)
{
    videoMuted_ = BoolOf(attrValue);
    if (videoView_ != nullptr) {
        videoView_->setMuted(videoMuted_);
    }
}

void VideoComponent::SetVideoSource(jerry_value_t attrValue)
{
    ACE_FREE(videoSourceUrl_);
    videoSourceUrl_ = MallocStringOf(attrValue);
    if (videoView_ != nullptr) {
        videoView_->SetVideoSrc(videoSourceUrl_);
    }
}

void VideoComponent::SetVideoAutoPlay(jerry_value_t attrValue)
{
    autoPlay_ = BoolOf(attrValue);
    if (videoView_ != nullptr) {
        videoView_->SetAutoPlayFlag(autoPlay_);
    }
}

void VideoComponent::SetVideoControls(jerry_value_t attrValue)
{
    if ((videoView_ != nullptr) && !BoolOf(attrValue)) {
        videoView_->HideVideoPanel();
    }
}

void VideoComponent::SetVideoShowFirstFrame(jerry_value_t attrValue)
{
    showFirstFrame_ = BoolOf(attrValue);
    if (videoView_ != nullptr) {
        videoView_->SetShowFirstFrame(showFirstFrame_);
    }
}

void VideoComponent::SetVideoLoop(jerry_value_t attrValue)
{
    loopFlag_ = BoolOf(attrValue);
    if (videoView_ != nullptr) {
        videoView_->SetLoopFlag(loopFlag_);
    }
}

void VideoComponent::SetVideoPoster(jerry_value_t attrValue)
{
    char* posterPath = MallocStringOf(attrValue);
    if (posterPath != nullptr) {
        if (videoView_ != nullptr) {
            videoView_->SetPosterSrc(posterPath);
        }
        ACE_FREE(posterPath);
    }
}

bool VideoComponent::ApplyPrivateStyle(const AppStyleItem *style)
{
    return false;
}

bool VideoComponent::SetPanelView()
{
    if (videoView_ == nullptr || videoPlayImageClickListener_ == nullptr) {
        return false;
    }
    PanelView *panelView = const_cast<PanelView *>(videoView_->GetPanelView());
    if (panelView == nullptr) {
        return false;
    }
    /* set video total time and slider range */
    int64_t totalPlayTime = 0;
    if (videoView_->GetDuration(totalPlayTime) == 0) {
        UISlider *slider = const_cast<UISlider *>(panelView->GetVideoSlider());
        if (slider == nullptr || totalPlayTime < 0 || totalPlayTime >= PanelView::MAX_SHOW_TIME) {
            return false;
        }
        slider->SetRange(totalPlayTime / PanelView::MILLIONS_PER_SECOND, 0);
    }

    /* set panel info when autoPlay */
    UIImageView *playImageView = const_cast<UIImageView *>(panelView->GetVideoPlayImage());
    if (playImageView == nullptr) {
        HILOG_ERROR(HILOG_MODULE_ACE, "video panel get play image view is nullptr");
        return false;
    }
    // set total video time to total label
    videoView_->UpdatePanelTimeText(false);
    if (autoPlay_) {
        if ((videoView_->Play()) == 0) {
            playImageView->SetSrc(GetVideoPlayImageOffInfo());
            videoPlayImageClickListener_->setVideoPlayImageClickStatus(true);
        } else {
            HILOG_ERROR(HILOG_MODULE_ACE, "video play failed");
            HandlePlaybackStartFailure();
            return false;
        }
    } else {
        playImageView->SetSrc(GetVideoPlayImageOnInfo());
        videoPlayImageClickListener_->setVideoPlayImageClickStatus(false);
    }
    /* set video volume & panel muted image */
    videoView_->UpdateMutedStatus();
    videoPlayImageClickListener_->setVideoMutedImageClickStatus(videoMuted_);
    videoView_->PanelRefreshLayout();
    return true;
}

void VideoComponent::OnViewAttached()
{
    if (videoView_ == nullptr) {
        return;
    }
    videoView_->SetVideoView();
    // read showFirstFrame and loop from JS options directly
    jerry_value_t attrs = jerryx_get_property_str(GetOptions(), ATTR_ATTRS);
    if (!jerry_value_is_undefined(attrs)) {
        jerry_value_t showFirstFrameVal = jerryx_get_property_str(attrs, "showFirstFrame");
        if (!jerry_value_is_undefined(showFirstFrameVal)) {
            showFirstFrame_ = BoolOf(showFirstFrameVal);
            videoView_->SetShowFirstFrame(showFirstFrame_);
        }
        jerry_release_value(showFirstFrameVal);
        jerry_value_t loopVal = jerryx_get_property_str(attrs, "loop");
        if (!jerry_value_is_undefined(loopVal)) {
            loopFlag_ = BoolOf(loopVal);
            videoView_->SetLoopFlag(loopFlag_);
            HILOG_INFO(HILOG_MODULE_ACE, "VideoComponent loop read from JS: %{public}d", loopFlag_);
        }
        jerry_release_value(loopVal);
    }
    jerry_release_value(attrs);
    if (videoView_->SetSource(videoSourceUrl_) != 0) {
        HILOG_ERROR(HILOG_MODULE_ACE, "PostRender video view SetSource failed");
        HandlePlaybackStartFailure();
        return;
    }
    if (videoView_->Prepare() != 0) {
        HILOG_ERROR(HILOG_MODULE_ACE, "PostRender video view prepare failed");
        HandlePlaybackStartFailure();
        return;
    }
    if (SetPanelView() == false) {
        HILOG_ERROR(HILOG_MODULE_ACE, "PostRender set panel view failed");
        return;
    }
}

void VideoComponent::HandlePlaybackStartFailure()
{
    if (videoView_ == nullptr) {
        return;
    }
    /* synchronous pipeline failures (a src rejected by SetSource -
     * missing file, out-of-capability stream - or a Play on the lazy
     * player before it was rebuilt) previously only logged an error
     * and returned: the component kept the playing UI state, the
     * progress pump looped on 00:00 forever and the JS onerror
     * handler never ran. STATE_STOPPED parks the pump
     * (OnPlayStateChanged drops isPlaying_) and resets the panel; the
     * listener marshals the onerror dispatch to the UI thread */
    videoView_->UpdatePlayState(VideoPlayState::STATE_STOPPED);
    if (videoEventListener_ != nullptr) {
        videoEventListener_->HandleLocalError();
    }
}

void VideoComponent::PostUpdate(uint16_t attrKeyId)
{
    if (videoView_ == nullptr) {
        HILOG_ERROR(HILOG_MODULE_ACE, "video component post update check args failed");
        return;
    }
    /* the attr-update runs inside the ui_lite input task - a live
     * TaskManager::TaskHandler execution: an inline forced render would
     * be reentrant (silently skipped by the isHandlerRunning_ guard)
     * and blocking here for the rebuild would starve the render pump.
     * Post the rebuild as a top-level task: its head renders the
     * poster before the teardown closes the VO video layer, covering
     * the VO base color (blue) window. A src swap is asynchronous in
     * web semantics anyway */
    PostVideoEventToUITask([this]() { RunDeferredAttrUpdate(); });
}

void VideoComponent::RunDeferredAttrUpdate()
{
    if (!ContainComponentNode(this)) {
        return; // component already released
    }
    videoView_->ShowPosterSynchronously();
    videoView_->WaitRebuildPlayerFinish();
    videoView_->SetVideoView();
    if (!SetPanelView()) {
        HILOG_ERROR(HILOG_MODULE_ACE, "PostUpdate set panel view failed");
    }
}
void VideoComponent::SetComponentReleasingFlag(bool releasing)
{
    isReleasing_ = releasing;
}

#if (FEATURE_UPDATE_VIDEO_PROGRESS_ASYNC == 1)
bool VideoComponent::PrepareProgressUpdatingThread()
{
    /* static primitives (updateLock_/updateCondition_) are already
     * initialized by their static initializers and live for the process
     * lifetime; they are never init-ed or destroyed per instance */
    pthread_t tid;
    pthread_attr_t attr;
    (void)pthread_attr_init(&attr);
    pthread_attr_setdetachstate(&attr, PTHREAD_CREATE_DETACHED);
    int ret = pthread_create(&tid, &attr, VideoComponent::UpdateProgressHandler, this);
    (void)pthread_attr_destroy(&attr);
    if (ret != 0) {
        HILOG_ERROR(HILOG_MODULE_ACE, "create video progress updating thread error, %{public}d", ret);
        return false;
    }
    isUpdatingHandlerQuited_ = false;
    return true;
}

void VideoComponent::UpdateProgress()
{
    if (isReleasing_ || !(isPlaying_)) {
        return;
    }
    if (videoView_ != nullptr) {
        // Gallery-style completion detection: check if currentTime >= duration
        // This is needed because PlayerImpl::NotifyPlaybackComplete may report
        // iscallbackNull=1, causing OnPlaybackComplete to never fire and
        // leaving the player in STATE_PLAYING forever.
        int64_t currentPosition = 0;
        int64_t duration = 0;
        if (videoView_->GetCurrentPosition(currentPosition) == 0 &&
            videoView_->GetDuration(duration) == 0 &&
            duration > 0 && currentPosition >= duration) {
            if (loopFlag_) {
                videoView_->UpdatePanelProgress();
                return;
            }
            HILOG_INFO(HILOG_MODULE_ACE,
                "VideoComponent: detected playback completion via polling: "
                "currentPosition=%{public}lld duration=%{public}lld",
                currentPosition, duration);
            videoView_->UpdatePanelProgressToTime(duration);
            if (videoEventListener_ != nullptr) {
                videoEventListener_->HandleLocalPlaybackComplete(true);
            }
            return;
        }
        videoView_->UpdatePanelProgress();
    }
}

void VideoComponent::SetVideoPlayingFlag(bool playing)
{
    isPlaying_ = playing;
}

bool VideoComponent::IsVideoPlaying() const
{
    return isPlaying_;
}

bool VideoComponent::IsComponentReleasing() const
{
    return isReleasing_;
}

void VideoComponent::NotifyUpdatingThreadDestroy()
{
    /* static primitives live for the process lifetime */
    isUpdatingHandlerQuited_ = true;
}

void VideoComponent::AddComponentNode(Component *component)
{
    if (component == nullptr) {
        return;
    }
    componentNodes_.PushBack(component);
}

void VideoComponent::RemoveComponentNode(const Component *component)
{
    if (component == nullptr) {
        return;
    }
    ListNode<Component *> *node = componentNodes_.Begin();
    while (node != componentNodes_.End()) {
        if (node->data_ == component) {
            componentNodes_.Remove(node);
            break;
        }
        node = node->next_;
    }
}

bool VideoComponent::ContainComponentNode(Component *component)
{
    if (component == nullptr) {
        return false;
    }
    ListNode<Component *> *node = componentNodes_.Begin();
    while (node != componentNodes_.End()) {
        if (node->data_ == component) {
            return true;
        }
        node = node->next_;
    }
    return false;
}

void VideoComponent::OnPlayStateChanged(VideoPlayState newState)
{
    HILOG_INFO(HILOG_MODULE_ACE, "OnPlayStateChanged called newState[%{public}d]", newState);
    int ret = pthread_mutex_lock(&updateLock_);
    if (ret != 0) {
        HILOG_ERROR(HILOG_MODULE_ACE, "mutex lock failed when playing state changed, %{public}d", ret);
        return;
    }
    switch (newState) {
        case VideoPlayState::STATE_PLAYING:
            SetVideoPlayingFlag(true);
            ret = pthread_cond_signal(&updateCondition_);
            if (ret != 0) {
                HILOG_ERROR(HILOG_MODULE_ACE, "condition signal failed when playing state changed, %{public}d", ret);
            }
            break;
        default:
            SetVideoPlayingFlag(false);
            break;
    }
    ret = pthread_mutex_unlock(&updateLock_);
    if (ret != 0) {
        HILOG_ERROR(HILOG_MODULE_ACE, "mutex unlock failed when playing state changed, %{public}d", ret);
    }
}

/* separated thread to trigger all update progress request */
void *VideoComponent::UpdateProgressHandler(void *arg)
{
    prctl(PR_SET_NAME, "UpdateProgressHandler");
    auto videoComponent = static_cast<VideoComponent *>(arg);
    if (videoComponent == nullptr) {
        HILOG_ERROR(HILOG_MODULE_ACE, "videoComponent is nullptr, fail to start loop");
        return nullptr;
    }

    HILOG_INFO(HILOG_MODULE_ACE, "start video progress updating loop");
    while (!(videoComponent->IsComponentReleasing())) {
        if (videoComponent->IsVideoPlaying()) {
            auto task = [videoComponent]() {
                // critical case that the video component has been released but the task is already in queue
                if (!ContainComponentNode(videoComponent)) {
                    return;
                }
                videoComponent->UpdateProgress();
            };
            HILOG_DEBUG(HILOG_MODULE_ACE, "video update progress");
            AceAbility::PostUITask(task);
            usleep(PanelView::UPDATE_CYCLE_MICRO_SECONDS); // request to update for every 250ms
        } else {
            // if the video is paused no need to post task
            int ret = pthread_mutex_lock(&updateLock_);
            if (ret != 0) {
                HILOG_ERROR(HILOG_MODULE_ACE, "mutex lock failed when updating progress, %{public}d", ret);
                break;
            }
            HILOG_INFO(HILOG_MODULE_ACE, "--- video panel update thread wating ----");
            ret = pthread_cond_wait(&updateCondition_, &updateLock_);
            if (ret != 0) {
                HILOG_ERROR(HILOG_MODULE_ACE, "condition wait failed when updating progress, %{public}d", ret);
                (void)pthread_mutex_unlock(&updateLock_);
                break;
            }
            ret = pthread_mutex_unlock(&updateLock_);
            if (ret != 0) {
                HILOG_ERROR(HILOG_MODULE_ACE, "mutex unlock failed when updating progress, %{public}d", ret);
                break;
            }
        }
    }
    videoComponent->NotifyUpdatingThreadDestroy();
    return nullptr;
}
#endif // FEATURE_UPDATE_VIDEO_PROGRESS_ASYNC
} // namespace ACELite
} // namespace OHOS

#endif // FEATURE_COMPONENT_VIDEO
