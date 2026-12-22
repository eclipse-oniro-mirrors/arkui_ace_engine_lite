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
#ifndef OHOS_ACELITE_VIDEO_COMPONENT_H
#define OHOS_ACELITE_VIDEO_COMPONENT_H

#include "acelite_config.h"
#if (FEATURE_COMPONENT_VIDEO == 1)
#if (FEATURE_UPDATE_VIDEO_PROGRESS_ASYNC == 1)
#include <pthread.h>
#include <unistd.h>
#endif // FEATURE_UPDATE_VIDEO_PROGRESS_ASYNC
#include "component.h"
#include "gfx_utils/list.h"
#include "panel_view.h"
#include "video_state_callback.h"
#include "video_view.h"

namespace OHOS {
namespace ACELite {
class VideoComponent;

class VideoPlayImageOnClickListener final : public UIView::OnClickListener {
public:
    ACE_DISALLOW_COPY_AND_MOVE(VideoPlayImageOnClickListener);
    explicit VideoPlayImageOnClickListener(VideoView *aceVideo)
        : video_(aceVideo),
          videoPlayImageClick_(false),
          videoMutedImageClick_(false) {}
    ~VideoPlayImageOnClickListener() {}
    bool OnClick(UIView &view, const ClickEvent &event) override
    {
        if (video_ == nullptr) {
            return false;
        }
        PanelView* panelView = const_cast<PanelView *>(video_->GetPanelView());
        if (panelView == nullptr) {
            return false;
        }
        UIView* clickArea = &view;
        UIView* playImageClickArea = const_cast<UIView *>(panelView->GetVideoPlayImageClickArea());
        if (playImageClickArea != nullptr && playImageClickArea == clickArea) {
            UIImageView* playImage = const_cast<UIImageView *>(panelView->GetVideoPlayImage());
            if (playImage != nullptr) {
                if (SetPlayImageInfo(playImage) == false) {
                    HILOG_ERROR(HILOG_MODULE_ACE, "set play image info failed.");
                    return false;
                }
            }
        }

        UIView* mutedImageClickArea = const_cast<UIView *>(panelView->GetVideoMutedImageClickArea());
        if (mutedImageClickArea != nullptr && mutedImageClickArea == clickArea) {
            UIImageView* mutedImage = const_cast<UIImageView *>(panelView->GetVideoMutedImage());
            if (mutedImage != nullptr) {
                if (SetMutedImageInfo(mutedImage) == false) {
                    HILOG_ERROR(HILOG_MODULE_ACE, "set muted image info failed.");
                    return false;
                }
            }
        }
        video_->PanelRefreshLayout();
        return true;
    }

    bool SetPlayImageInfo(UIImageView* playImage)
    {
        if (video_ == nullptr || playImage == nullptr) {
            return false;
        }
        if (videoPlayImageClick_) {
            if ((video_->Pause()) == 0) {
                playImage->SetSrc(GetVideoPlayImageOnInfo());
                videoPlayImageClick_ = false;
                return true;
            }
        } else {
            if (StartPlaybackWithFallback()) {
                playImage->SetSrc(GetVideoPlayImageOffInfo());
                videoPlayImageClick_ = true;
                return true;
            }
        }
        return false;
    }

    bool SetMutedImageInfo(UIImageView* mutedImage)
    {
        if (video_ == nullptr || mutedImage == nullptr) {
            return false;
        }
        if (videoMutedImageClick_) {
            if (video_->SetVolume(PanelView::DEFAULT_VOLUME_VALUE) == 0) {
                mutedImage->SetSrc(GetVideoMutedImageOnInfo());
                videoMutedImageClick_ = false;
                return true;
            }
        } else {
            if (video_->SetVolume(0) == 0) {
                mutedImage->SetSrc(GetVideoMutedImageOffInfo());
                video_->setMuted(true);
                videoMutedImageClick_ = true;
                return true;
            }
        }
        return false;
    }

    bool setVideoPlayImageClickStatus(bool status)
    {
        videoPlayImageClick_ = status;
        return true;
    }

    bool setVideoMutedImageClickStatus(bool status)
    {
        videoMutedImageClick_ = status;
        return true;
    }

private:
    // Play() is rejected when the player is stuck in STATE_ERROR after EOS;
    // recreate the player once and retry, so a finished video can restart.
    bool StartPlaybackWithFallback()
    {
        if ((video_->Play()) == 0) {
            return true;
        }
        HILOG_WARN(HILOG_MODULE_ACE, "Play failed, try to recreate player");
        return video_->RecreatePlayer() && ((video_->Play()) == 0);
    }

    VideoView* video_;
    bool videoPlayImageClick_;
    bool videoMutedImageClick_;
};

class VideoSliderEventListener final: public UISlider::UISliderEventListener, public UISlider::OnClickListener {
public:
    ACE_DISALLOW_COPY_AND_MOVE(VideoSliderEventListener);
    explicit VideoSliderEventListener(VideoView *aceVideo)
        : video_(aceVideo), playSeekingFunc_(UNDEFINED), progressValue_(0) {}
    ~VideoSliderEventListener()
    {
        ReleaseJerryValue(playSeekingFunc_, VA_ARG_END_FLAG);
    }

    void OnChange(int32_t progress) override
    {
        if (video_ == nullptr) {
            return;
        }
        progressValue_ = progress;
        /* the finger owns the panel visuals while the slider is dragged: set
         * the dragging flag so the periodic refresh skips its native
         * label/slider writes. The refresh pump itself keeps running (the
         * player is still playing), so a release whose seek fails can no
         * longer freeze the progress bar */
        video_->SetProgressDragging(true);
        video_->SetCurrentPlayTimeText(progress);
        video_->PanelRefreshLayout();
        // call js registered on seeking function
        if (!jerry_value_is_function(playSeekingFunc_)) {
            return;
        }
        video_->CallJSFunctionWithOnePara(playSeekingFunc_, progress);
    }

    bool OnClick(UIView &view, const ClickEvent& event) override
    {
        if (SetPlayPositionInfo(progressValue_)) {
            HILOG_DEBUG(HILOG_MODULE_ACE, "slider onClick video to %{public}d", progressValue_);
            return true;
        }
        return false;
    }
    void OnRelease(int32_t progress) override
    {
        if (SetPlayPositionInfo(progress)) {
            HILOG_DEBUG(HILOG_MODULE_ACE, "slider release video to %{public}d", progress);
        }
    }

    bool SetPlayPositionInfo(int32_t progressValue)
    {
        if (video_ == nullptr) {
            return false;
        }
        /* the finger is up: always end the drag, the refresh must resume
         * even when the seek fails */
        video_->SetProgressDragging(false);
        int64_t playPosition = progressValue * PanelView::MILLIONS_PER_SECOND;
        if (video_->SeekTo(playPosition) == 0) {
            video_->SetCurrentPlayTimeText(progressValue);
            video_->PanelRefreshLayout();
        }
        return true;
    }

    void SetOnPlaySeekingFuncName(jerry_value_t bindFunc)
    {
        playSeekingFunc_ = jerry_acquire_value(bindFunc);
    }
private:
    VideoView* video_;
    jerry_value_t playSeekingFunc_;
    int32_t progressValue_;
};

class VideoEventListener final: public OHOS::Media::PlayerCallback {
public:
    ACE_DISALLOW_COPY_AND_MOVE(VideoEventListener);
    VideoEventListener(VideoView *aceVideo, VideoPlayImageOnClickListener *imageClickListener,
                       VideoComponent *owner)
        : playErrorFunc_(UNDEFINED),
          playCompleteFunc_(UNDEFINED),
          playSeekedFunc_(UNDEFINED),
          video_(aceVideo),
          playImageListener_(imageClickListener),
          owner_(owner) {}

    ~VideoEventListener()
    {
        ReleaseJerryValue(playErrorFunc_, playCompleteFunc_, playSeekedFunc_, VA_ARG_END_FLAG);
    }
    void OnError(int32_t errorType, int32_t errorCode) override;

    /* synchronous pipeline failures (SetSource rejects a missing or
     * unopenable src, Play meets a lazy player that was never built)
     * never produce the async OnError callback - media_lite reports
     * runtime pipeline errors only, so the component routes its own
     * API failures through the same reporting path */
    void HandleLocalError();

    void OnPlaybackComplete() override;

    void HandleLocalPlaybackComplete(bool triggeredByPolling)
    {
        if (video_ == nullptr) {
            return;
        }
        /* only stop the progress UI when the player really stopped. The
         * closed-source pipeline reports completion-like signals while it
         * keeps decoding (a demuxer EOF fires during an in-flight seek, the
         * VDEC retries its VB allocation errors internally): killing the
         * refresh pump on such a spurious signal froze the progress bar
         * while the video kept playing (on-board: dragging the progress
         * back to zero) */
        const Media::Player* player = video_->GetVideoPlayer();
        if ((player == nullptr) || !(const_cast<Media::Player*>(player)->IsPlaying())) {
            video_->UpdatePlayState(VideoPlayState::STATE_STOPPED);
        }
        // Gallery-style recovery: no automatic player rebuild.
        // Reasons:
        // 1. PlayerCallback is unreliable (iscallbackNull = 1): OnPlaybackComplete often never fires.
        // 2. Even when PrepareRebuildPlayerThread is scheduled, the detached thread may not run.
        // 3. A rebuilt player comes back without a registered callback.
        // Instead, completion is detected manually and the rebuild is user-triggered (in OnClick).
        // call js complete function
        if (jerry_value_is_function(playCompleteFunc_)) {
            // call with the page's viewModel as "this" like every other video
            // event (CallJSFunctionOnRoot); the previous UNDEFINED context made
            // translated strict-mode handlers throw a TypeError on every
            // finish, breaking all finish-driven page logic
            jerry_release_value(CallJSFunctionOnRoot(playCompleteFunc_, nullptr, 0));
        }
        // update play image when video play complete
        PanelView* panelView = const_cast<PanelView *>(video_->GetPanelView());
        if (panelView == nullptr) {
            return;
        }
        UIImageView* playImage = const_cast<UIImageView *>(panelView->GetVideoPlayImage());
        if (playImage == nullptr || playImageListener_ == nullptr) {
            return;
        }
        playImage->SetSrc(GetVideoPlayImageOnInfo());
        playImageListener_->setVideoPlayImageClickStatus(false);
        video_->PanelRefreshLayout();
        HILOG_DEBUG(HILOG_MODULE_ACE,
            "video play complete (source=%{public}s).",
            triggeredByPolling ? "polling" : "callback");
    }

    void OnInfo(int type, int extra) override
    {
        /* media_lite (as of this build) forwards OnVideoSizeChanged
         * through the ON_INFO message code (player_server.cpp sends
         * ON_INFO from PalyerCallbackImpl::OnVideoSizeChanged), so the
         * stream size arrives here as (width, height) - consume it for
         * the aspect fit */
        if ((video_ != nullptr) && (type > 0) && (extra > 0)) {
            video_->SetVideoSize(type, extra);
        }
        HILOG_DEBUG(HILOG_MODULE_ACE, "video play on Info. type= %{public}d, extra= %{public}d", type, extra);
    }

    void OnVideoSizeChanged(int width, int height) override
    {
        /* fires once the ON_INFO forwarding bug above is fixed
         * upstream; keep both paths so the aspect fit works either
         * way */
        if (video_ != nullptr) {
            video_->SetVideoSize(width, height);
        }
        HILOG_DEBUG(HILOG_MODULE_ACE, "Video Size Changed. width= %{public}d, height= %{public}d", width, height);
    }

    void OnRewindToComplete() override;

    void SetOnErrorFuncName(jerry_value_t bindFunc)
    {
        playErrorFunc_ = jerry_acquire_value(bindFunc);
    }

    void SetOnPlayCompleteFuncName(jerry_value_t bindFunc)
    {
        playCompleteFunc_ = jerry_acquire_value(bindFunc);
    }

    void SetOnPlaySeekedFuncName(jerry_value_t bindFunc)
    {
        playSeekedFunc_ = jerry_acquire_value(bindFunc);
    }

private:
    void ReportPlaybackError(int32_t errorType, int32_t errorCode);
    void ResetStoppedPlayerIcon();

    jerry_value_t playErrorFunc_;
    jerry_value_t playCompleteFunc_;
    jerry_value_t playSeekedFunc_;
    VideoView* video_;
    VideoPlayImageOnClickListener* playImageListener_;
    VideoComponent* owner_;
};

class VideoComponent : public Component, public VideoStateCallback {
public:
    ACE_DISALLOW_COPY_AND_MOVE(VideoComponent);
    VideoComponent(jerry_value_t options, jerry_value_t children, AppStyleManager* styleManager);
    ~VideoComponent() override {}
    void OnPlayStateChanged(VideoPlayState newState) override;

protected:
    bool CreateNativeViews() override;
    void ReleaseNativeViews() override;
    UIView *GetComponentRootView() const override;
    bool SetPrivateAttribute(uint16_t attrKeyId, jerry_value_t attrValue) override;
    bool ApplyPrivateStyle(const AppStyleItem* style) override;
    void OnViewAttached() override;
    void PostUpdate(uint16_t attrKeyId) override;
    bool RegisterPrivateEventListener(uint16_t eventTypeId, jerry_value_t funcValue, bool isStopPropagation) override;

    static List<Component *> componentNodes_;

private:
    bool SetPanelView();
    void SetMuted(jerry_value_t attrValue);
    void SetVideoSource(jerry_value_t attrValue);
    void SetVideoAutoPlay(jerry_value_t attrValue);
    void SetVideoControls(jerry_value_t attrValue);
    void SetVideoShowFirstFrame(jerry_value_t attrValue);
    void SetVideoLoop(jerry_value_t attrValue);
    void SetVideoPoster(jerry_value_t attrValue);
    void RegisterNativeFunctions();
    bool RegisterVideoEventListener();
    bool PrepareProgressUpdatingThread();
    void UpdatePlayImageInfo(bool playFlag);
    void HandlePlaybackStartFailure();
    void RunDeferredAttrUpdate();
    static void RecreatePlayerOnUITask(VideoView *nativeVideo, VideoComponent *videoComponent);
    void UpdateProgress();
    void SetVideoPlayingFlag(bool playing);
    void SetComponentReleasingFlag(bool releasing);
    bool IsComponentReleasing() const;
    bool IsVideoPlaying() const;
    void NotifyUpdatingThreadDestroy();
    static void AddComponentNode(Component *component);
    static void RemoveComponentNode(const Component *component);
public:
    /* registry lookup used by marshalled media-event tasks (pump pattern) to
     * detect an already-released component; compares the pointer value only */
    static bool ContainComponentNode(Component *component);
private:
    static void VideoStateCallback(VideoPlayState state);
    static void *UpdateProgressHandler(void *arg);

    static JSValue Start(const jerry_value_t func,
                         const jerry_value_t context,
                         const jerry_value_t args[],
                         const jerry_length_t argsNum);
    static JSValue Pause(const jerry_value_t func,
                         const jerry_value_t context,
                         const jerry_value_t args[],
                         const jerry_length_t argsNum);
    static JSValue SetCurrentTime(const jerry_value_t func,
                                  const jerry_value_t context,
                                  const jerry_value_t args[],
                                  const jerry_length_t argsNum);

    static JSValue SetVolume(const jerry_value_t func,
                             const jerry_value_t context,
                             const jerry_value_t args[],
                             const jerry_length_t argsNum);

    static JSValue SetLoop(const jerry_value_t func,
                           const jerry_value_t context,
                           const jerry_value_t args[],
                           const jerry_length_t argsNum);

    static JSValue GetDuration(const jerry_value_t func,
                              const jerry_value_t context,
                              const jerry_value_t args[],
                              const jerry_length_t argsNum);

    static JSValue GetCurrentTime(const jerry_value_t func,
                                 const jerry_value_t context,
                                 const jerry_value_t args[],
                                 const jerry_length_t argsNum);

    static const char * const FUNC_START;
    static const char * const FUNC_PAUSE;
    static const char * const FUNC_SET_CURRENT_TIME;
    static const char * const FUNC_SET_Volume;
    static const char * const FUNC_SET_LOOP;
    static const char * const FUNC_GET_DURATION;
    static const char * const FUNC_GET_CURRENT_TIME;

    char* videoSourceUrl_;
    VideoView* videoView_;
    std::shared_ptr<VideoEventListener> videoEventListener_;
    VideoSliderEventListener* videoSliderListener_;
    VideoPlayImageOnClickListener* videoPlayImageClickListener_;
    bool autoPlay_;
    bool videoMuted_;
    bool isPlaying_;
    bool isReleasing_;
    /* true when the thread is NOT running: starts true (no thread),
     * set false on successful thread creation, true again on exit */
    bool isUpdatingHandlerQuited_;
#if (FEATURE_UPDATE_VIDEO_PROGRESS_ASYNC == 1)
    static pthread_mutex_t updateLock_;
    static pthread_cond_t updateCondition_;
#endif // FEATURE_UPDATE_VIDEO_PROGRESS_ASYNC
    bool showFirstFrame_;
    bool loopFlag_;
};
} // namespace ACELite
} // namespace OHOS
#endif // FEATURE_COMPONENT_VIDEO
#endif // OHOS_ACELITE_VIDEO_COMPONENT_H
