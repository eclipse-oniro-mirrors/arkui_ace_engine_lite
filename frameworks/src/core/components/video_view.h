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
#ifndef OHOS_ACELITE_VIDEO_VIEW_H
#define OHOS_ACELITE_VIDEO_VIEW_H

#include "acelite_config.h"
#ifdef FEATURE_COMPONENT_VIDEO
#include <pthread.h>
#include <sys/prctl.h>
#include <unistd.h>
#include <functional>
#include "ace_log.h"
#include "flex_layout.h"
#include "js_fwk_common.h"
#include "js_app_context.h"
#include "panel_view.h"
#include "player.h"
#include "ui_font.h"
#include "ui_image_view.h"
#include "ui_label.h"
#include "ui_slider.h"
#include "ui_surface_view.h"
#include "ui_view.h"
#if (FEATURE_COMPONENT_XCOMPONENT == 1)
#include "components/ui_xcomponent_view.h"
#include "surface_utils.h"
#endif
#include "ui_view_group.h"
#include "video_state_callback.h"

namespace OHOS {
namespace ACELite {
class VideoComponent;

/*
 * Marshal a closure touching jerryscript and/or UIViews onto the UI thread.
 * Media events (OnError / OnPlaybackComplete / OnRewindToComplete) arrive on
 * the IPC binder thread and the player rebuild runs on a detached thread,
 * while the JS engine and the view tree are strictly UI-thread-only — a
 * foreign-thread call corrupts the engine state (on-board REF LIMIT aborts).
 * Falls back to inline execution when no UI environment exists (TDD door),
 * keeping the door's synchronous semantics.
 */
void PostVideoEventToUITask(const std::function<void()> &task);
class VideoView : public FlexLayout, public MemoryHeap {
public:
    ACE_DISALLOW_COPY_AND_MOVE(VideoView);
    VideoView();
    ~VideoView();
    bool CreateVideoView();
    void SetVideoView();
    void PanelRefreshLayout();

    /* player info */
    int32_t Prepare();

    int32_t Play();

    int32_t Pause();

    int32_t Stop();

    int32_t SeekTo(int64_t currentTime);

    int32_t SetVolume(float volumeValue);

    int32_t GetCurrentPosition(int64_t &currentPosition);

    int32_t GetDuration(int64_t &duration);

    int32_t SetSource(const char * const videoSourceUrl);

    const Media::Player* GetPlayer() const
    {
        return videoPlayer_;
    }

    /* video pannel info */
    const PanelView* GetPanelView() const
    {
        return panelView_;
    }

    const bool GetMuted() const
    {
        return mutedFlag_;
    }

    void setMuted(bool muted)
    {
        mutedFlag_ = muted;
    }

    void SetVideoSrc(char* src)
    {
        videoSrc_ = src;
    }

    const char* GetVideoSrc() const
    {
        return videoSrc_;
    }

    const bool GetAutoPlayFlag() const
    {
        return autoPlayFlag_;
    }

    void SetAutoPlayFlag(bool autoPlayFlag)
    {
        autoPlayFlag_ = autoPlayFlag;
    }

    void UpdateMutedStatus();

    bool HideVideoPanel();

    const Media::Player* GetVideoPlayer() const;

    void UpdatePanelProgress();

    void SetPlayStateCallback(VideoStateCallback *callback)
    {
        playStateCallback_ = callback;
    }

    void UpdatePlayState(VideoPlayState newState);

    bool WaitRebuildPlayerFinish();

    void PrepareRebuildPlayerThread();

    /* set video event sync call back functions */
    void SetPlayEventListener(const std::shared_ptr<Media::PlayerCallback> &cb)
    {
        playEventListener_ = cb;
    }

    const std::shared_ptr<Media::PlayerCallback> GetPlayEventListener() const
    {
        return playEventListener_;
    }

    const jerry_value_t GetPrepareSyncCBFunc() const
    {
        return preparedSyncCallBackFunc_;
    }

    const jerry_value_t GetStartSyncCBFunc() const
    {
        return startSyncCallBackFunc_;
    }

    const jerry_value_t GetPauseSyncCBFunc() const
    {
        return pauseSyncCallBackFunc_;
    }

    const jerry_value_t GetTimeUpdateSyncCBFunc() const
    {
        return timeUpdateSyncCallBackFunc_;
    }

    void SetPrepareSyncCBFunc(jerry_value_t& callBackFunc)
    {
        preparedSyncCallBackFunc_ = jerry_acquire_value(callBackFunc);
    }
    void SetStartSyncCBFunc(jerry_value_t& callBackFunc)
    {
        startSyncCallBackFunc_ = jerry_acquire_value(callBackFunc);
    }
    void SetPauseSyncCBFunc(jerry_value_t& callBackFunc)
    {
        pauseSyncCallBackFunc_ = jerry_acquire_value(callBackFunc);
    }
    void SetTimeUpdateSyncCBFunc(jerry_value_t& callBackFunc)
    {
        timeUpdateSyncCallBackFunc_ = jerry_acquire_value(callBackFunc);
    }

    void FormatTime(uint32_t inSeconds, char* outBuffer, uint8_t bufferLength);
    void UpdatePanelTimeText(bool currentTime = true);
    void SetCurrentPlayTimeText(int32_t inSeconds);
    void CallJSFunctionWithOnePara(const jerry_value_t &callBackFunc, const int64_t inputValue);
    /* rewind-complete dispatcher: consumes the pending seek (dedupe
     * against the position pump) and fires the seeked event */
    void OnRewindToCompleteOnUI();
    void ArmPendingSeeked(int64_t targetMs, int64_t beforeMs);
    void PostSeekedDispatch();
    void CheckPendingSeeked(int64_t positionMs);
    void RefreshRegionAfterPrepare();

    void LayoutChildren(bool needInvalidate = false) override;
    /*
     * The surface the player renders into. The host view owns it: with
     * UISurfaceView the surface is reached directly, with the XComponent view
     * it is looked up by its surface id (the view creates and registers it).
     */
    Surface *GetHostSurface() const;
    /*
     * Deliver the prepared event on the UI thread. Split out of Prepare so
     * the marshalled dispatch body does not push Prepare past the allowed
     * nesting depth.
     */
    void DispatchPreparedEvent(int64_t durationMs);
    int32_t SeekTo(int64_t currentTime, int32_t mode);
    /**
     * Recreate and prepare the player (gallery-style recovery) to escape the
     * video_player_state_error(128) state after EOS.
     * - Reset() performs a lightweight reset (Release is NOT called, so the
     *   registered callback survives)
     * - SetSource and Prepare are issued again
     * @return true if the player was recreated and prepared successfully
     */
    bool RecreatePlayer();
    void SetShowFirstFrame(bool showFirstFrame)
    {
        showFirstFrame_ = showFirstFrame;
    }
    void SetLoopFlag(bool loop)
    {
        /* store only; applied to the player in Prepare() and, for runtime
         * toggling, by VideoComponent::SetLoop (player must not be idle) */
        loopFlag_ = loop;
    }
    const bool GetLoopFlag() const
    {
        return loopFlag_;
    }
    /*
     * Owns the panel visuals while a progress drag is in flight: the periodic
     * refresh then skips its native label/slider writes (see
     * UpdatePanelTimeText). Used by the band drag handler and by the panel
     * slider listener.
     */
    void SetProgressDragging(bool dragging)
    {
        progressDragging_ = dragging;
    }
    void SetPosterSrc(const char* posterSrc);

    /* read-only accessors for TDD assertions: poster path is owned by the view */
    const char* GetPosterSrc() const
    {
        return posterSrc_;
    }
    void ShowPoster(bool show);
    /* show the poster AND force one synchronous render pass: the caller
     * is about to block the UI thread (player rebuild), so the poster
     * must be on the framebuffer before the teardown opens a VO base
     * color window */
    void ShowPosterSynchronously();
    /* store the video stream size and re-run the aspect-fit layout (the
     * re-layout is posted to the UI thread); called from both OnInfo and
     * OnVideoSizeChanged */
    void SetVideoSize(int32_t width, int32_t height);
    /**
     * Force the progress panel to the given time (used on completion to show
     * the duration instead of lastSendVdecPts_).
     * @param timeMs the time to display, in milliseconds; usually the duration
     */
    void UpdatePanelProgressToTime(int64_t timeMs);
    /* back-pointer to the owning component: marshalled tasks (e.g. the
     * prepared-event dispatch from the rebuild thread) use it with the
     * component registry to detect an already-released component — the
     * pump-task guard pattern */
    void SetOwnerComponent(VideoComponent *owner)
    {
        owner_ = owner;
    }
    void SetPlaySeekedSyncCBFunc(jerry_value_t& callBackFunc)
    {
        seekedSyncCallBackFunc_ = jerry_acquire_value(callBackFunc);
    }
    void SetStopSyncCBFunc(jerry_value_t& callBackFunc)
    {
        stopSyncCallBackFunc_ = jerry_acquire_value(callBackFunc);
    }

    const jerry_value_t GetStopSyncCBFunc() const
    {
        return stopSyncCallBackFunc_;
    }
protected:
    /*
     * The slider couples its hit area to the drawn track, so on a small
     * screen the 5 pixel track of the panel is nearly impossible to grab.
     * These handlers take the touches of the whole control panel row that
     * belong to the progress bar and turn them into a seek.
     */
    bool OnPressEvent(const PressEvent &event) override;
    bool OnDragEvent(const DragEvent &event) override;
    bool OnDragEndEvent(const DragEvent &event) override;
    bool OnReleaseEvent(const ReleaseEvent &event) override;

private:
    /*
     * Maps a touch on the progress bar of the panel to a progress value.
     * Returns false when the touch is not on the progress bar.
     */
    void SetVideoPanel();
    void SetSurfaceView();
    bool ResetPlayer();
    bool DestroyPlayer();
    bool CreatePlayer();
    static void *RebuildPlayerHandler(void *arg);

    bool HandleProgressTouch(const Point &pos);
    void ComputeAspectFitRect(int16_t viewWidth, int16_t viewHeight, int16_t &fitX,
                              int16_t &fitY, int16_t &fitWidth, int16_t &fitHeight);
    void RefreshSurfaceRegion();
    void UpdateSurfaceRegion(int16_t fitX, int16_t fitY, int16_t fitWidth,
                             int16_t fitHeight);
    static pthread_mutex_t rebuildPlayerlock_;
    static pthread_cond_t rebuildPlayerCondition_;
    /* predicate for WaitRebuildPlayerFinish */

    PanelView* panelView_;
    Media::Player* videoPlayer_;
#if (FEATURE_COMPONENT_XCOMPONENT == 1)
    UIXComponentView* surfaceView_;
#else
    UISurfaceView* surfaceView_;
#endif
    std::shared_ptr<Media::PlayerCallback> playEventListener_;
    VideoStateCallback* playStateCallback_;
    jerry_value_t preparedSyncCallBackFunc_;
    jerry_value_t startSyncCallBackFunc_;
    jerry_value_t pauseSyncCallBackFunc_;
    jerry_value_t timeUpdateSyncCallBackFunc_;
    char* videoSrc_;
    bool mutedFlag_;
    bool autoPlayFlag_;
    bool showFirstFrame_;
    bool loopFlag_;
    bool progressDragging_;
    int32_t progressDragValue_;
    int32_t videoWidth_;
    int32_t videoHeight_;
    VideoComponent* owner_;
    UIImageView* posterView_;
    char* posterSrc_;
    jerry_value_t seekedSyncCallBackFunc_;
    jerry_value_t stopSyncCallBackFunc_;
    /* pending seek target (ms) armed by SeekTo; the position pump and
     * the rewind-complete callback race to consume it exactly once */
    int32_t pendingSeekedMs_;
    int32_t seekedPositionBeforeMs_;
    bool rebuildDone_;
};
} // namespace ACELite
} // namespace OHOS

#endif // FEATURE_COMPONENT_VIDEO
#endif // OHOS_ACELITE_VIDEO_VIEW_H
