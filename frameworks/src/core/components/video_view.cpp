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

#include "video_view.h"
#include "video_state_callback.h"
#include "ace_ability.h"
#include "video_component.h"
#include "task_manager.h"
#include <string>
#include <unistd.h>
#include "screen.h"

namespace OHOS {
namespace ACELite {
/* fallback screen size for the very early page build, before the Screen
 * singleton is initialized; the system gallery uses the same
 * DEFAULT_SCR_* pattern. All real geometry comes from
 * Screen::GetInstance() at runtime */
static constexpr int16_t FALLBACK_SCREEN_WIDTH = 960;
static constexpr int16_t FALLBACK_SCREEN_HEIGHT = 480;

pthread_mutex_t VideoView::rebuildPlayerlock_ = PTHREAD_MUTEX_INITIALIZER;
pthread_cond_t VideoView::rebuildPlayerCondition_ = PTHREAD_COND_INITIALIZER;

void PostVideoEventToUITask(const std::function<void()> &task)
{
    if (!AceAbility::PostUITask(task)) {
        // no UI environment (e.g. TDD door binary): run inline, preserving the
        // synchronous semantics the door tests rely on
        task();
    }
}

VideoView::VideoView()
    : panelView_(nullptr),
      videoPlayer_(nullptr),
      surfaceView_(nullptr),
      playEventListener_(nullptr),
      playStateCallback_(nullptr),
      preparedSyncCallBackFunc_(UNDEFINED),
      startSyncCallBackFunc_(UNDEFINED),
      pauseSyncCallBackFunc_(UNDEFINED),
      timeUpdateSyncCallBackFunc_(UNDEFINED),
      videoSrc_(nullptr),
      mutedFlag_(false),
      autoPlayFlag_(false),
      showFirstFrame_(false),
      loopFlag_(false),
      progressDragging_(false),
      progressDragValue_(0),
      videoWidth_(0),
      videoHeight_(0),
      owner_(nullptr),
      posterView_(nullptr),
      posterSrc_(nullptr),
      seekedSyncCallBackFunc_(UNDEFINED),
      stopSyncCallBackFunc_(UNDEFINED),
      pendingSeekedMs_(-1),
      seekedPositionBeforeMs_(-1),
      rebuildDone_(false) {}
bool VideoView::CreateVideoView()
{
    videoPlayer_ = new Media::Player();
#if (FEATURE_COMPONENT_XCOMPONENT == 1)
    surfaceView_ = new UIXComponentView();
#else
    surfaceView_ = new UISurfaceView();
#endif
    panelView_ = new PanelView();
    if ((videoPlayer_ == nullptr) || (surfaceView_ == nullptr) ||
        (panelView_ == nullptr) || !(panelView_->InitView())) {
        return false;
    }
#if (FEATURE_COMPONENT_XCOMPONENT == 1)
    if (!surfaceView_->IsReady()) {
        HILOG_ERROR(HILOG_MODULE_ACE, "VideoView XComponent view is not ready");
        return false;
    }
#endif
    /* the view itself must stay transparent: the video picture and the
     * floating panel both live inside its rect, an opaque default
     * background would cover them */
    SetStyle(STYLE_BACKGROUND_OPA, OPA_TRANSPARENT);
    /* children render in add order (later sibling on top): surface first,
     * poster over the surface, panel on top so the controls float over
     * both the poster and the picture */
    Add(surfaceView_);
    posterView_ = new UIImageView();
    if (posterView_ != nullptr) {
        posterView_->SetVisible(false);
        Add(posterView_);
    }
    Add(panelView_);
    LayoutChildren();
    return true;
}

void VideoView::SetVideoView()
{
    SetSurfaceView();
    SetVideoPanel();
    LayoutChildren();
}

void VideoView::LayoutChildren(bool needInvalidate)
{
    /* no CSS dimensions on the <video> element: ACE Lite has no implicit
     * layout, so the UIView would default to 1x1 and the letterbox math
     * would have a degenerate input. Fill the screen instead (matches the
     * standard-system behavior where <video> sizes itself to the parent) */
    if ((GetWidth() <= 1) && (GetHeight() <= 1)) {
        int16_t screenWidth = Screen::GetInstance().GetWidth();
        int16_t screenHeight = Screen::GetInstance().GetHeight();
        if ((screenWidth > 0) && (screenHeight > 0)) {
            Resize(screenWidth, screenHeight);
            HILOG_INFO(HILOG_MODULE_ACE, "VideoView auto-fill: no CSS dimensions, resize to screen %dx%d",
                       screenWidth, screenHeight);
        }
    }
    if ((GetWidth() <= 0) || (GetHeight() <= 0)) {
        return;
    }
    /* floating control panel layout, positioned manually: the surface spans
     * the whole view and the panel overlays the bottom strip, so the video
     * picture (and the poster) run under the panel */
    /* the surface rect comes from the aspect fit in SetSurfaceView,
     * which also republishes the VO region - one single source of truth
     * for the video rect, re-applied on every panel refresh */
    SetSurfaceView();
    if (posterView_ != nullptr) {
        posterView_->SetPosition(0, 0);
        posterView_->SetWidth(GetWidth());
        posterView_->SetHeight(GetHeight());
        posterView_->Invalidate();
    }
    if (panelView_ != nullptr) {
        panelView_->SetPosition(0, GetHeight() - PanelView::DEFAULT_PANEL_HEIGHT);
        panelView_->SetWidth(GetWidth());
        panelView_->SetHeight(PanelView::DEFAULT_PANEL_HEIGHT);
        panelView_->Invalidate();
    }
}

void VideoView::ComputeAspectFitRect(int16_t viewWidth, int16_t viewHeight, int16_t &fitX,
                                     int16_t &fitY, int16_t &fitWidth, int16_t &fitHeight)
{
    fitX = 0;
    fitY = 0;
    fitWidth = viewWidth;
    fitHeight = viewHeight;
    if ((videoWidth_ > 0) && (videoHeight_ > 0) && (viewWidth > 0) && (viewHeight > 0)) {
        float ratioX = static_cast<float>(videoWidth_) / viewWidth;
        float ratioY = static_cast<float>(videoHeight_) / viewHeight;
        if (ratioX > ratioY) {
            fitHeight = static_cast<int16_t>(videoHeight_ / ratioX);
            fitY = static_cast<int16_t>((viewHeight - fitHeight) / 2); // 2: half
        } else {
            fitWidth = static_cast<int16_t>(videoWidth_ / ratioY);
            fitX = static_cast<int16_t>((viewWidth - fitWidth) / 2); // 2: half
        }
    }
}

/* Recompute the aspect fit from the current view size and publish the VO region.
 * Only reads view geometry and writes surface user data, so unlike
 * SetSurfaceView it is safe to call from the player rebuild thread. */
void VideoView::RefreshSurfaceRegion()
{
    if (surfaceView_ == nullptr) {
        return;
    }
    int16_t fitX = 0;
    int16_t fitY = 0;
    int16_t fitWidth = 0;
    int16_t fitHeight = 0;
    ComputeAspectFitRect(GetWidth(), GetHeight(), fitX, fitY, fitWidth, fitHeight);
    UpdateSurfaceRegion(fitX, fitY, fitWidth, fitHeight);
}

void VideoView::UpdateSurfaceRegion(int16_t fitX, int16_t fitY, int16_t fitWidth,
                                    int16_t fitHeight)
{
    /* runtime screen size (the system gallery queries Screen the same
     * way): every VO-space limit below follows the real panel instead of
     * hardcoded numbers */
    int16_t screenWidth = Screen::GetInstance().GetWidth();
    int16_t screenHeight = Screen::GetInstance().GetHeight();
    if (screenWidth <= 0) {
        HILOG_WARN(HILOG_MODULE_ACE, "VideoView screen width query failed (%{public}d), fallback to %{public}d",
                   screenWidth, FALLBACK_SCREEN_WIDTH);
        screenWidth = FALLBACK_SCREEN_WIDTH;
    }
    if (screenHeight <= 0) {
        HILOG_WARN(HILOG_MODULE_ACE, "VideoView screen height query failed (%{public}d), fallback to %{public}d",
                   screenHeight, FALLBACK_SCREEN_HEIGHT);
        screenHeight = FALLBACK_SCREEN_HEIGHT;
    }
    /* the VO video layer runs ROTATE_270 over the portrait panel, so its
     * coordinate space is portrait: layer width = screen height, layer
     * height = screen width. Sizes swap axes and a UI rect (x, y, w, h)
     * maps to (layerW - y - h, x, h, w): the fullscreen 960x480 UI rect
     * maps to the full 480x960 portrait extent that way, a centered
     * letterbox stays centered */
    int16_t voLayerWidth = screenHeight;
    int16_t voLayerHeight = screenWidth;
    Surface *surface = GetHostSurface();
    if (surface == nullptr) {
        HILOG_ERROR(HILOG_MODULE_ACE, "VideoView host surface is null");
        return;
    }
#if (FEATURE_COMPONENT_XCOMPONENT == 1)
    // the XComponent view only owns the surface, so the video region is
    // published here for the VO layer. All four keys are mandatory: the
    // player reads them with std::stoi, so an unset key would abort the
    // media service.
    int16_t regionX = voLayerWidth - fitY - fitHeight;
    int16_t regionY = fitX;
    int16_t regionWidth = fitHeight;
    int16_t regionHeight = fitWidth;
    surface->SetUserData("region_position_x", std::to_string(regionX));
    surface->SetUserData("region_position_y", std::to_string(regionY));
    surface->SetUserData("region_width", std::to_string(regionWidth));
    surface->SetUserData("region_height", std::to_string(regionHeight));
    HILOG_INFO(HILOG_MODULE_ACE,
        "VideoView VO region: video(%d,%d) fit(%d,%d,%d,%d) screen(%d,%d) -> vo(%d,%d,%d,%d)",
        videoWidth_, videoHeight_, fitX, fitY, fitWidth, fitHeight, screenWidth, screenHeight,
        regionX, regionY, regionWidth, regionHeight);
#else
    if (fitWidth > voLayerWidth) {
        int16_t voWidth = (fitHeight > voLayerWidth) ? voLayerWidth : fitHeight;
        int16_t voHeight = (fitWidth > voLayerHeight) ? voLayerHeight : fitWidth;
        surface->SetUserData("region_width", std::to_string(voWidth));
        surface->SetUserData("region_height", std::to_string(voHeight));
        HILOG_INFO(HILOG_MODULE_ACE, "VideoView VO dim swap: ui(%d,%d) -> vo(%d,%d)",
            fitWidth, fitHeight, voWidth, voHeight);
    }
#endif
}

void VideoView::SetSurfaceView()
{
    if (surfaceView_ == nullptr) {
        HILOG_DEBUG(HILOG_MODULE_ACE, "native VideoView get surfaceView is nullptr");
        return;
    }
    int16_t viewWidth = GetWidth();
    int16_t viewHeight = GetHeight();
    /* aspect-fit the video stream into the view (gallery-style
     * letterbox): fit the limiting axis, center the other; without a
     * known stream size the surface keeps filling the whole view and the
     * fit re-runs when the size callback arrives */
    int16_t fitX = 0;
    int16_t fitY = 0;
    int16_t fitWidth = viewWidth;
    int16_t fitHeight = viewHeight;
    ComputeAspectFitRect(viewWidth, viewHeight, fitX, fitY, fitWidth, fitHeight);
    /* the surface takes the fitted rect: the control panel still floats
     * over the bottom strip and the poster covers the whole view */
    surfaceView_->SetPosition(fitX, fitY);
    surfaceView_->SetWidth(fitWidth);
    surfaceView_->SetHeight(fitHeight);
    surfaceView_->Invalidate();

    UpdateSurfaceRegion(fitX, fitY, fitWidth, fitHeight);
}

void VideoView::SetVideoSize(int32_t width, int32_t height)
{
    if ((width <= 0) || (height <= 0)) {
        return;
    }
    if ((videoWidth_ == width) && (videoHeight_ == height)) {
        return;
    }
    videoWidth_ = width;
    videoHeight_ = height;
    /* re-run the aspect fit and republish the region: the size arrives on
     * the binder thread during Prepare while the pipeline reads the
     * region keys at the layer config on Play, so marshal the view
     * operations to the UI thread - they land before the autoplay Play */
    PostVideoEventToUITask([this]() {
        SetSurfaceView();
    });
}

Surface *VideoView::GetHostSurface() const
{
#if (FEATURE_COMPONENT_XCOMPONENT == 1)
    if (surfaceView_ == nullptr) {
        return nullptr;
    }
    // the XComponent view creates its surface in the constructor and the
    // surface registers itself in SurfaceUtils, so it is reachable by its id
    return SurfaceUtils::GetInstance()->GetSurface(surfaceView_->GetSurfaceId());
#else
    return (surfaceView_ != nullptr) ? surfaceView_->GetSurface() : nullptr;
#endif
}

void VideoView::PanelRefreshLayout()
{
    if (panelView_ == nullptr) {
        return;
    }
    panelView_->LayoutChildren();
    panelView_->Invalidate();
    LayoutChildren();
}

VideoView::~VideoView()
{
    if (!DestroyPlayer()) {
        HILOG_ERROR(HILOG_MODULE_ACE, "videoView destroy player failed");
    }
    ACE_DELETE(panelView_);
    ACE_DELETE(surfaceView_);
    ACE_DELETE(posterView_);
    ACE_FREE(posterSrc_);
    jerry_release_value(preparedSyncCallBackFunc_);
    jerry_release_value(startSyncCallBackFunc_);
    jerry_release_value(pauseSyncCallBackFunc_);
    jerry_release_value(timeUpdateSyncCallBackFunc_);
    jerry_release_value(seekedSyncCallBackFunc_);
    jerry_release_value(stopSyncCallBackFunc_);
    (void)pthread_mutex_destroy(&rebuildPlayerlock_);
    (void)pthread_cond_destroy(&rebuildPlayerCondition_);
}

const Media::Player *VideoView::GetVideoPlayer() const
{
    return videoPlayer_;
}

/* player info */
void VideoView::DispatchPreparedEvent(int64_t durationMs)
{
    if ((owner_ == nullptr) || !VideoComponent::ContainComponentNode(owner_)) {
        return; // component already released
    }
    if (!jerry_value_is_function(preparedSyncCallBackFunc_)) {
        return;
    }
    jerry_value_t arg = jerry_create_object();
    jerry_value_t durationVal = jerry_create_number(durationMs / PanelView::MILLIONS_PER_SECOND);
    jerryx_set_property_str(arg, "duration", durationVal);
    jerry_release_value(CallJSFunctionOnRoot(preparedSyncCallBackFunc_, &arg, 1));
    ReleaseJerryValue(arg, durationVal, VA_ARG_END_FLAG);
}

int32_t VideoView::Prepare()
{
    if ((videoPlayer_ != nullptr) && (surfaceView_ != nullptr)) {
        if (showFirstFrame_) {
            Media::Format format;
            format.PutIntValue(Media::PAUSE_AFTER_PLAY, 1);
            videoPlayer_->SetParameter(format);
            HILOG_INFO(HILOG_MODULE_ACE, "VideoView set pause after play for first frame");
        }
        if (loopFlag_) {
            videoPlayer_->EnableSingleLooping(true);
            HILOG_INFO(HILOG_MODULE_ACE, "VideoView set single looping");
        }
        if (videoPlayer_->Prepare() == 0) {
            Surface *surface = GetHostSurface();
            if (surface == nullptr) {
                HILOG_DEBUG(HILOG_MODULE_ACE, "surfaceView get surface failed");
                return -1;
            }
            /* the region must be refreshed before SetVideoSurface: the
             * region only travels inside the SetSurface IPC payload (see
             * RefreshRegionAfterPrepare) */
            RefreshRegionAfterPrepare();
            videoPlayer_->SetVideoSurface(surface);
            /* prepared-event dispatch. Prepare also runs on the detached rebuild
             * thread during a src swap, and the engine is strictly UI-thread-only:
             * EVERY jerry call of this dispatch (is_function / create / set /
             * acquire / call / release) runs on the UI thread — foreign-thread
             * calls corrupt the engine's reference accounting (on-board fatal:
             * an object count reached 1023 through a concurrent check-then-
             * increment race). durationMs is a plain int64 fetched natively. */
            int64_t durationMs = 0;
            GetDuration(durationMs);
            PostVideoEventToUITask([this, durationMs]() {
                DispatchPreparedEvent(durationMs);
            });
            HILOG_DEBUG(HILOG_MODULE_ACE, "native VideoView prepare");
            return 0;
        }
    }
    return -1;
}

/* The surface region only reaches the media service inside the SetSurface
 * IPC payload (the server reads the x/y/w/h strings there; client-side user
 * data written afterwards never travels), so the letterbox fit must be
 * refreshed BEFORE SetVideoSurface. Prepare just completed on the server,
 * so the stream size is queryable synchronously; the OnInfo callback stays
 * as a late safety net. The UI-side surface repositioning is posted to the
 * UI thread because Prepare may run on the player rebuild thread. */
void VideoView::RefreshRegionAfterPrepare()
{
    int32_t streamWidth = 0;
    int32_t streamHeight = 0;
    videoPlayer_->GetVideoWidth(streamWidth);
    videoPlayer_->GetVideoHeight(streamHeight);
    if ((streamWidth > 0) && (streamHeight > 0) &&
        ((streamWidth != videoWidth_) || (streamHeight != videoHeight_))) {
        videoWidth_ = streamWidth;
        videoHeight_ = streamHeight;
        RefreshSurfaceRegion();
        PostVideoEventToUITask([this] { SetSurfaceView(); });
    }
}

int32_t VideoView::Play()
{
    if ((videoPlayer_ != nullptr) && (videoPlayer_->Play() == 0)) {
        ShowPoster(false);
        if (jerry_value_is_function(startSyncCallBackFunc_)) {
            jerry_release_value(CallJSFunctionOnRoot(startSyncCallBackFunc_, nullptr, 0));
        }
        UpdatePlayState(VideoPlayState::STATE_PLAYING);
        HILOG_DEBUG(HILOG_MODULE_ACE, "native VideoView play");
        return 0;
    }
    return -1;
}

int32_t VideoView::Pause()
{
    if ((videoPlayer_ != nullptr) && (videoPlayer_->Pause() == 0)) {
        /* call js pause play sync callback function */
        if (jerry_value_is_function(pauseSyncCallBackFunc_)) {
            jerry_release_value(CallJSFunctionOnRoot(pauseSyncCallBackFunc_, nullptr, 0));
        }
        UpdatePlayState(VideoPlayState::STATE_PAUSED);
        HILOG_DEBUG(HILOG_MODULE_ACE, "native VideoView Pause");
        return 0;
    }
    return -1;
}

int32_t VideoView::Stop()
{
    if ((videoPlayer_ != nullptr) && (videoPlayer_->Stop() == 0)) {
        HILOG_DEBUG(HILOG_MODULE_ACE, "native VideoView Stop");
        UpdatePlayState(VideoPlayState::STATE_STOPPED);
        if (jerry_value_is_function(stopSyncCallBackFunc_)) {
            jerry_release_value(CallJSFunctionOnRoot(stopSyncCallBackFunc_, nullptr, 0));
        }
        return 0;
    }
    return -1;
}

bool VideoView::WaitRebuildPlayerFinish()
{
    int retCode = pthread_mutex_lock(&rebuildPlayerlock_);
    if (retCode != 0) {
        HILOG_ERROR(HILOG_MODULE_ACE, "WaitRebuildPlayerFinish mutex lock failed: %{public}d", retCode);
        return false;
    }
    PrepareRebuildPlayerThread();
    (void)pthread_cond_wait(&rebuildPlayerCondition_, &rebuildPlayerlock_);
    retCode = pthread_mutex_unlock(&rebuildPlayerlock_);
    if (retCode != 0) {
        HILOG_ERROR(HILOG_MODULE_ACE, "WaitRebuildPlayerFinish mutex unlock failed: %{public}d", retCode);
        return false;
    }
    return true;
}

void VideoView::PrepareRebuildPlayerThread()
{
    pthread_t threadId;
    pthread_attr_t attr;
    pthread_attr_init(&attr);
    pthread_attr_setdetachstate(&attr, PTHREAD_CREATE_DETACHED);
    int retCode = pthread_create(&threadId, &attr, VideoView::RebuildPlayerHandler, this);
    if (retCode != 0) {
        HILOG_ERROR(HILOG_MODULE_ACE, "fork play complete thread failed, %{public}d", retCode);
        return;
    }
}

void *VideoView::RebuildPlayerHandler(void *arg)
{
    VideoView *videoView = static_cast<VideoView *>(arg);
    HILOG_DEBUG(HILOG_MODULE_ACE, "rebuild player handler");
    prctl(PR_SET_NAME, "VideoPlayerRebuildHandler");
    if (!videoView->ResetPlayer()) {
        HILOG_ERROR(HILOG_MODULE_ACE, "videoView reset player failed");
    }
    return nullptr;
}

bool VideoView::ResetPlayer()
{
    (void)pthread_mutex_lock(&rebuildPlayerlock_);
    if (!DestroyPlayer()) {
        HILOG_ERROR(HILOG_MODULE_ACE, "videoView destroy player failed");
    }
    if (!CreatePlayer()) {
        HILOG_ERROR(HILOG_MODULE_ACE, "videoView create player failed");
    }
    (void)pthread_mutex_unlock(&rebuildPlayerlock_);
    rebuildDone_ = true;
    int retCode = pthread_cond_signal(&rebuildPlayerCondition_);
    if (retCode != 0) {
        HILOG_ERROR(HILOG_MODULE_ACE, "mutex unlock failed: %{public}d", retCode);
        return false;
    }
    return true;
}

bool VideoView::DestroyPlayer()
{
    if (videoPlayer_ == nullptr) {
        return false;
    }
    if (videoPlayer_->IsPlaying() && videoPlayer_->Stop() != 0) {
        HILOG_ERROR(HILOG_MODULE_ACE, "DestroyPlayer fail to stop videoplayer");
    }
    if (videoPlayer_->Reset() != 0) {
        HILOG_ERROR(HILOG_MODULE_ACE, "DestroyPlayer fail to reset videoplayer");
    }
    if (videoPlayer_->Release() != 0) {
        HILOG_ERROR(HILOG_MODULE_ACE, "DestroyPlayer fail to release videoplayer");
    }
    delete videoPlayer_;
    videoPlayer_ = nullptr;
    HILOG_DEBUG(HILOG_MODULE_ACE, "delete player");
    return true;
}

bool VideoView::CreatePlayer()
{
    videoPlayer_ = new Media::Player();
    if (videoPlayer_ == nullptr) {
        HILOG_ERROR(HILOG_MODULE_ACE, "fail to create videoplayer");
        return false;
    }
    videoPlayer_->SetPlayerCallback(playEventListener_);
    const float volumeValue = mutedFlag_ ? 0 : PanelView::DEFAULT_VOLUME_VALUE;
    SetVolume(volumeValue);
    if (SetSource(videoSrc_) != 0) {
        HILOG_ERROR(HILOG_MODULE_ACE, "video view SetSource failed");
        return false;
    }
    if (Prepare() != 0) {
        HILOG_ERROR(HILOG_MODULE_ACE, "video view prepare failed");
        return false;
    }
    HILOG_DEBUG(HILOG_MODULE_ACE, "reCreate player success");
    return true;
}

bool VideoView::RecreatePlayer()
{
    HILOG_DEBUG(HILOG_MODULE_ACE, "RecreatePlayer enter");
    if (videoPlayer_ == nullptr) {
        HILOG_ERROR(HILOG_MODULE_ACE, "videoPlayer_ is null");
        return false;
    }

    // Stop first if the video is still playing
    if (videoPlayer_->IsPlaying()) {
        if (videoPlayer_->Stop() != 0) {
            HILOG_ERROR(HILOG_MODULE_ACE, "RecreatePlayer: stop failed");
        }
    }

    // Lightweight reset WITHOUT Release: this is the critical part, Release
    // would drop the registered callback_ on the service side
    if (videoPlayer_->Reset() != 0) {
        HILOG_ERROR(HILOG_MODULE_ACE, "RecreatePlayer: reset failed");
        return false;
    }

    // Set the video source again
    if (SetSource(videoSrc_) != 0) {
        HILOG_ERROR(HILOG_MODULE_ACE, "RecreatePlayer: SetSource failed");
        return false;
    }

    // Set the video surface again
    if (surfaceView_ != nullptr) {
        Surface *surface = GetHostSurface();
        if (surface != nullptr) {
            if (videoPlayer_->SetVideoSurface(surface) != 0) {
                HILOG_ERROR(HILOG_MODULE_ACE, "RecreatePlayer: SetVideoSurface failed");
                return false;
            }
        }
    }

    // Prepare the player again
    if (Prepare() != 0) {
        HILOG_ERROR(HILOG_MODULE_ACE, "RecreatePlayer: Prepare failed");
        return false;
    }

    HILOG_DEBUG(HILOG_MODULE_ACE, "RecreatePlayer success");
    return true;
}

void VideoView::UpdatePlayState(VideoPlayState newState)
{
    /* any play-state transition ends an in-flight progress drag: player
     * side transitions must never leave the drag flag latched */
    progressDragging_ = false;
    if (playStateCallback_ != nullptr) {
        playStateCallback_->OnPlayStateChanged(newState);
    }
}

bool VideoView::HandleProgressTouch(const Point &pos)
{
    if (panelView_ == nullptr) {
        return false;
    }
    UISlider *slider = const_cast<UISlider *>(panelView_->GetVideoSlider());
    if (slider == nullptr) {
        return false;
    }
    /* the touch has to be on the control panel row and on the progress bar:
     * the band extends a full panel height above the strip (over the video
     * picture), so with the strip itself the grab target is about 100px
     * tall for a finger, while the touchable panel children (buttons,
     * slider) still consume their own rects first */
    Rect panelRect = panelView_->GetOrigRect();
    int32_t bandTop = panelRect.GetTop() - panelRect.GetHeight();
    if ((pos.y < bandTop) || (pos.y > panelRect.GetBottom())) {
        return false;
    }
    Rect sliderRect = slider->GetOrigRect();
    if ((pos.x < sliderRect.GetLeft()) || (pos.x > sliderRect.GetRight())) {
        return false;
    }
    int32_t rangeMax = slider->GetRangeMax();
    int32_t trackWidth = slider->GetValidWidth();
    if ((rangeMax <= 0) || (trackWidth <= 0)) {
        return false;
    }
    /* the slider maps the touch with the same geometry: the track starts at
     * the left of the view plus the half of the gap of the valid width */
    int32_t startX = sliderRect.GetLeft() + (slider->GetWidth() - trackWidth) / 2;
    int32_t value = (pos.x - startX) * rangeMax / trackWidth;
    if (value < 0) {
        value = 0;
    } else if (value > rangeMax) {
        value = rangeMax;
    }
    slider->SetValue(value);
    if (value > 0) {
        /* the time label helper rejects a zero position with an error log */
        SetCurrentPlayTimeText(value);
    }
    /* the finger owns the panel visuals while dragging: set the flag so the
     * periodic progress refresh skips its native label/slider writes (the
     * thumb must follow the finger, not the playhead). The refresh pump
     * itself keeps running - the player is still playing - so a release
     * that lands outside the progress band or a failed seek can no longer
     * freeze the progress bar. Remember the latest value: the release
     * commits it wherever the finger lands */
    progressDragging_ = true;
    progressDragValue_ = value;
    HILOG_INFO(HILOG_MODULE_ACE, "VideoView progress touch value=%d", value);
    return true;
}

bool VideoView::OnPressEvent(const PressEvent &event)
{
    if (HandleProgressTouch(event.GetCurrentPos())) {
        return true;
    }
    return FlexLayout::OnPressEvent(event);
}

bool VideoView::OnDragEvent(const DragEvent &event)
{
    if (HandleProgressTouch(event.GetCurrentPos())) {
        return true;
    }
    return FlexLayout::OnDragEvent(event);
}

bool VideoView::OnDragEndEvent(const DragEvent &event)
{
    /* the finger is up: commit the drag to its last in-band value. A
     * release landing outside the progress band must not lose the seek,
     * otherwise the refresh bounces the thumb back to the playhead */
    if (progressDragging_) {
        progressDragging_ = false;
        /* the finger landing point IS the play start: commit the drag with an
         * accurate seek (decode forward to the target before rendering), not the
         * keyframe-snapping default used by the JS API single-arg path */
        if (SeekTo(static_cast<int64_t>(progressDragValue_) * PanelView::MILLIONS_PER_SECOND,
                   Media::PLAYER_SEEK_CLOSEST) == 0) {
            HILOG_INFO(HILOG_MODULE_ACE, "VideoView progress seek done value=%d", progressDragValue_);
        }
        return true;
    }
    return FlexLayout::OnDragEndEvent(event);
}

bool VideoView::OnReleaseEvent(const ReleaseEvent &event)
{
    /* releasing the finger commits the drag to its last in-band value, even
     * when the release point falls outside the progress band */
    if (progressDragging_) {
        progressDragging_ = false;
        /* the finger landing point IS the play start: commit the drag with an
         * accurate seek (decode forward to the target before rendering), not the
         * keyframe-snapping default used by the JS API single-arg path */
        if (SeekTo(static_cast<int64_t>(progressDragValue_) * PanelView::MILLIONS_PER_SECOND,
                   Media::PLAYER_SEEK_CLOSEST) == 0) {
            HILOG_INFO(HILOG_MODULE_ACE, "VideoView progress seek done value=%d", progressDragValue_);
        }
        return true;
    }
    return FlexLayout::OnReleaseEvent(event);
}
int32_t VideoView::SeekTo(int64_t currentTime)
{
    if (videoPlayer_ == nullptr) {
        return -1;
    }
    /* read the pre-seek position BEFORE Rewind: the server reports the
     * target position synchronously once Rewind returns, so an after-read
     * would always equal the target and the position pump's
     * "position actually moved" guard could never pass */
    int64_t beforeMs = -1;
    (void)GetCurrentPosition(beforeMs);
    if (videoPlayer_->Rewind(currentTime, Media::PlayerSeekMode::PLAYER_SEEK_CLOSEST_SYNC) == 0) {
        HILOG_DEBUG(HILOG_MODULE_ACE, "native VideoView SeekTo %{public}lld", currentTime);
        ArmPendingSeeked(currentTime, beforeMs);
        PostSeekedDispatch();
        return 0;
    }
    return -1;
}

int32_t VideoView::SeekTo(int64_t currentTime, int32_t mode)
{
    if (videoPlayer_ == nullptr) {
        return -1;
    }
    int64_t beforeMs = -1;
    (void)GetCurrentPosition(beforeMs);
    if (videoPlayer_->Rewind(currentTime, mode) == 0) {
        HILOG_DEBUG(HILOG_MODULE_ACE, "native VideoView SeekTo %{public}lld mode %{public}d", currentTime, mode);
        ArmPendingSeeked(currentTime, beforeMs);
        PostSeekedDispatch();
        return 0;
    }
    return -1;
}

/* Arm the pending seek target: every completion path (seek acceptance,
 * position pump, platform rewind-complete callback) funnels through
 * OnRewindToCompleteOnUI and only an armed pending fires, so the seeked
 * event is reported exactly once. The pre-seek position is remembered
 * so the pump's "position actually moved" guard stays meaningful for
 * backward seeks. */
void VideoView::ArmPendingSeeked(int64_t targetMs, int64_t beforeMs)
{
    seekedPositionBeforeMs_ = static_cast<int32_t>(beforeMs);
    pendingSeekedMs_ = static_cast<int32_t>(targetMs);
}

/* Fire the seeked event off the seek acceptance: the position pump parks
 * while paused and the platform rewind-complete callback travels on a
 * channel that goes stale after player recreation on vanilla media_lite,
 * so the accepted seek itself is the authoritative trigger. The posted
 * task runs on the next UI iteration (no jerry reentrancy from inside
 * the setCurrentTime handler) and consumes the pending through the
 * shared dispatcher. */
void VideoView::PostSeekedDispatch()
{
    PostVideoEventToUITask([this]() { OnRewindToCompleteOnUI(); });
}

int32_t VideoView::SetVolume(float volumeValue)
{
    if ((videoPlayer_ != nullptr) && videoPlayer_->SetVolume(volumeValue, volumeValue) == 0) {
        HILOG_DEBUG(HILOG_MODULE_ACE, "native VideoView setVolume %{public}f", volumeValue);
        return 0;
    }
    return -1;
}

int32_t VideoView::GetCurrentPosition(int64_t &currentPosition)
{
    if ((videoPlayer_ != nullptr) && videoPlayer_->GetCurrentTime(currentPosition) == 0) {
        HILOG_DEBUG(HILOG_MODULE_ACE, "native VideoView GetCurrentTime %{public}lld", currentPosition);
        return 0;
    }
    return -1;
}

void VideoView::OnRewindToCompleteOnUI()
{
    /* exactly-once gate: only an armed pending fires; a call with no
     * pending is a stale duplicate from one of the other paths */
    if (pendingSeekedMs_ < 0) {
        HILOG_DEBUG(HILOG_MODULE_ACE, "seeked already reported, skip");
        return;
    }
    int64_t positionMs = -1;
    if (GetCurrentPosition(positionMs) != 0) {
        positionMs = (pendingSeekedMs_ >= 0) ? pendingSeekedMs_ : -1;
    }
    pendingSeekedMs_ = -1;
    if (!jerry_value_is_function(seekedSyncCallBackFunc_)) {
        return;
    }
    int64_t seekedValue = (positionMs >= 0) ? positionMs : 0;
    CallJSFunctionWithOnePara(seekedSyncCallBackFunc_, seekedValue / PanelView::MILLIONS_PER_SECOND);
    HILOG_DEBUG(HILOG_MODULE_ACE, "video seek to play complete.");
}

/* get video total time */
int32_t VideoView::GetDuration(int64_t &duration)
{
    if ((videoPlayer_ != nullptr) && videoPlayer_->GetDuration(duration) == 0) {
        HILOG_DEBUG(HILOG_MODULE_ACE, "native VideoView GetDuration %{public}lld", duration);
        return 0;
    }
    return -1;
}

int32_t VideoView::SetSource(const char * const videoSourceUrl)
{
    if ((videoPlayer_ == nullptr) || (videoSourceUrl == nullptr)) {
        HILOG_DEBUG(HILOG_MODULE_ACE, "native VideoView videoSourceUrl is nullptr");
        return -1;
    }
    std::string uri(videoSourceUrl);
    std::map<std::string, std::string> header;
    Media::Source source(uri, header);
    if (videoPlayer_->SetSource(source) == 0) {
        HILOG_DEBUG(HILOG_MODULE_ACE, "native VideoView set source success, %{public}s", videoSourceUrl);
        return 0;
    }
    return -1;
}

/* panel info */
bool VideoView::HideVideoPanel()
{
    if (panelView_ == nullptr) {
        return false;
    }
    UILabel* curPlayTime = const_cast<UILabel *>(panelView_->GetCurTimeText());
    if (curPlayTime != nullptr) {
        curPlayTime->SetVisible(false);
    }
    UIImageView* playImage = const_cast<UIImageView *>(panelView_->GetVideoPlayImage());
    if (playImage != nullptr) {
        playImage->SetVisible(false);
    }
    UISlider* slider = const_cast<UISlider *>(panelView_->GetVideoSlider());
    if (slider != nullptr) {
        slider->SetVisible(false);
    }
    UILabel* totalTimeLabel = const_cast<UILabel *>(panelView_->GetVideoTotalTimeText());
    if (totalTimeLabel != nullptr) {
        totalTimeLabel->SetVisible(false);
    }
    UIImageView* mutedImage = const_cast<UIImageView *>(panelView_->GetVideoMutedImage());
    if (mutedImage != nullptr) {
        mutedImage->SetVisible(false);
    }

    panelView_->SetVisible(false);
    PanelRefreshLayout();
    HILOG_DEBUG(HILOG_MODULE_ACE, "native VideoView hide control panel");
    return true;
}

void VideoView::SetVideoPanel()
{
    if (panelView_ == nullptr) {
        HILOG_DEBUG(HILOG_MODULE_ACE, "native VideoView get panel view is nullptr");
        return;
    }
    const int16_t panelViewWidth = GetWidth();
    const int16_t panelViewHeight = PanelView::DEFAULT_PANEL_HEIGHT;
    // Upstream 48px icon visuals restored. The tap area is enlarged without
    // touching the visuals: PanelView wraps each icon in a transparent
    // click-area view (80 x panel height) and ui_lite hit-tests by the view
    // rect, so the finger gets a row-high target while the panel keeps the
    // upstream look.
    const int16_t imageWidth = 48;
    const int16_t imageHeight = 48;
    /* set panelView layout children from left to right in one row */
    (reinterpret_cast<FlexLayout *>(panelView_))->SetLayoutDirection(LAYOUT_HOR);
    SetMajorAxisAlign(OHOS::ALIGN_CENTER);
    panelView_->SetWidth(panelViewWidth);
    panelView_->SetHeight(panelViewHeight);
    /* set video current play time label in video panel */

    UILabel* curTimeLabel = const_cast<UILabel *>(panelView_->GetCurTimeText());
    if (curTimeLabel != nullptr) {
        panelView_->SetTextInPanel(curTimeLabel);
    }
    UIImageView* playImage = const_cast<UIImageView *>(panelView_->GetVideoPlayImage());
    if (playImage != nullptr) {
        panelView_->SetImageInPanel(playImage, imageWidth, imageHeight, GetVideoPlayImageOnInfo());
    }
    /* set video total time label in video panel */
    UILabel* totalTimeLabel = const_cast<UILabel *>(panelView_->GetVideoTotalTimeText());
    if (totalTimeLabel != nullptr) {
        panelView_->SetTextInPanel(totalTimeLabel);
    }
    /* set muted image in video panel */
    UIImageView* mutedImage = const_cast<UIImageView *>(panelView_->GetVideoMutedImage());
    if (mutedImage != nullptr) {
        panelView_->SetImageInPanel(mutedImage, imageWidth, imageHeight, GetVideoMutedImageOffInfo());
    }
    /* video slider set last in video panel, because slider width depend others */
    // Use the duration as the slider range so the progress bar can fill to
    // the full duration
    int64_t durationMs = 0;
    if (GetDuration(durationMs) == 0 && durationMs > 0) {
        panelView_->SetVideoSlider(static_cast<int32_t>(durationMs / PanelView::MILLIONS_PER_SECOND));
    } else {
        panelView_->SetVideoSlider(); // fallback to default
    }
}

void VideoView::UpdatePanelProgress()
{
    // update current play position time
    UpdatePanelTimeText(true);
}

void VideoView::UpdatePanelProgressToTime(int64_t timeMs)
{
    if (panelView_ == nullptr || timeMs < 0) {
        return;
    }

    // Update the current-time label directly, without calling GetCurrentPosition
    UILabel *curTimeLabel = const_cast<UILabel *>(panelView_->GetCurTimeText());
    if (curTimeLabel != nullptr) {
        const uint8_t timeStrLength = 16;
        char timeStr[timeStrLength] = {0};
        FormatTime(static_cast<uint32_t>(timeMs / PanelView::MILLIONS_PER_SECOND), timeStr, timeStrLength);
        curTimeLabel->SetText(timeStr);
        curTimeLabel->Invalidate();
    }

    // Update the slider value (the slider range is [0, durationSec])
    UISlider* videoSlider = const_cast<UISlider *>(panelView_->GetVideoSlider());
    if (videoSlider != nullptr) {
        videoSlider->SetValue(timeMs / PanelView::MILLIONS_PER_SECOND);
        videoSlider->Invalidate();
    }

    PanelRefreshLayout();
    HILOG_DEBUG(HILOG_MODULE_ACE, "--- UpdatePanelProgressToTime set time =%{public}lld -----",
        timeMs / PanelView::MILLIONS_PER_SECOND);
}

void VideoView::SetCurrentPlayTimeText(int32_t inSeconds)
{
    if (panelView_ == nullptr || inSeconds < 0 || inSeconds >= (PanelView::MAX_HOURS * PanelView::SECONDS_PER_HOUR)) {
        HILOG_ERROR(HILOG_MODULE_ACE, "input duration inSeconds time exception");
        return;
    }
    UILabel *curTimeLabel = const_cast<UILabel *>(panelView_->GetCurTimeText());
    if (curTimeLabel == nullptr) {
        return;
    }
    const uint8_t timeStrLength = 16;
    char timeStr[timeStrLength] = {0};
    FormatTime(inSeconds, timeStr, timeStrLength);
    curTimeLabel->SetText(timeStr);
    curTimeLabel->Invalidate();
}

/* Fire the seeked event when the polled position lands on the pending seek
 * target: the platform rewind-complete notification travels on a callback
 * channel that goes stale after player recreation on vanilla media_lite, so
 * the position pump is the authoritative completion signal; the callback
 * path consumes the same pending flag, so the event fires exactly once. */
void VideoView::CheckPendingSeeked(int64_t positionMs)
{
    if (pendingSeekedMs_ < 0) {
        return;
    }
    const int32_t seekedLandToleranceMs = 1500;
    bool landed = (positionMs != seekedPositionBeforeMs_) &&
        (positionMs > pendingSeekedMs_ - seekedLandToleranceMs) &&
        (positionMs < pendingSeekedMs_ + seekedLandToleranceMs);
    if (!landed) {
        return;
    }
    int64_t seekedValue = pendingSeekedMs_;
    pendingSeekedMs_ = -1;
    HILOG_INFO(HILOG_MODULE_ACE, "seeked via position pump, position=%{public}lld", positionMs);
    if (!jerry_value_is_function(seekedSyncCallBackFunc_)) {
        return;
    }
    CallJSFunctionWithOnePara(seekedSyncCallBackFunc_, seekedValue / PanelView::MILLIONS_PER_SECOND);
}

void VideoView::UpdatePanelTimeText(bool currentTime)
{
    if (panelView_ == nullptr) {
        return;
    }
    UILabel *timeLabel = currentTime ?
        const_cast<UILabel *>(panelView_->GetCurTimeText()) :
        const_cast<UILabel *>(panelView_->GetVideoTotalTimeText());
    if (timeLabel == nullptr) {
        return;
    }

    int64_t duration = 0;
    if (currentTime) {
        if (GetCurrentPosition(duration) != 0) {
            HILOG_ERROR(HILOG_MODULE_ACE, "UpdatePanelTimeText GetCurrentPosition failed");
            return;
        }
    } else {
        if (GetDuration(duration) != 0) {
            HILOG_ERROR(HILOG_MODULE_ACE, "UpdatePanelTimeText GetDuration failed");
            return;
        }
    }
    if (duration < 0 || duration >= PanelView::MAX_SHOW_TIME) {
        HILOG_ERROR(HILOG_MODULE_ACE, "input duration exception");
        duration = 0;
    }
    const uint8_t timeStrLength = 16;
    char timeStr[timeStrLength] = {0};
    FormatTime((duration / PanelView::MILLIONS_PER_SECOND), timeStr, timeStrLength);
    HILOG_DEBUG(HILOG_MODULE_ACE, "--- set time =%{public}s -----", timeStr);
    if (!progressDragging_) {
        /* while the finger drags the progress bar the drag handler owns the
         * panel visuals; the timeupdate event below still fires */
        timeLabel->SetText(timeStr);
        timeLabel->Invalidate();
        PanelRefreshLayout();
        // update video slider status when play changed
        UISlider* videoSlider = const_cast<UISlider *>(panelView_->GetVideoSlider());
        if (videoSlider != nullptr && currentTime) {
            videoSlider->SetValue(duration / PanelView::MILLIONS_PER_SECOND);
            videoSlider->Invalidate();
        }
    }
    /* fire the seeked event when the polled position lands on the
     * pending seek target (see CheckPendingSeeked) */
    CheckPendingSeeked(duration);
    // call js timeupdate callback function regardless of controls
    if (!jerry_value_is_function(timeUpdateSyncCallBackFunc_)) {
        return;
    }
    CallJSFunctionWithOnePara(timeUpdateSyncCallBackFunc_, duration / PanelView::MILLIONS_PER_SECOND);
}

void VideoView::UpdateMutedStatus()
{
    if (panelView_ == nullptr) {
        HILOG_ERROR(HILOG_MODULE_ACE, "video view get mpanelView_ is nullptr");
        return;
    }
    UIImageView *mutedImageView = const_cast<UIImageView *>(panelView_->GetVideoMutedImage());
    if (mutedImageView == nullptr) {
        HILOG_ERROR(HILOG_MODULE_ACE, "video view get muted image view is nullptr");
        return;
    }
    float volumeValue = mutedFlag_ ? 0 : PanelView::DEFAULT_VOLUME_VALUE;
    const ImageInfo* mutedImageSrc = mutedFlag_ ? GetVideoMutedImageOffInfo() : GetVideoMutedImageOnInfo();
    if (SetVolume(volumeValue) != 0) {
        HILOG_ERROR(HILOG_MODULE_ACE, "video set volume failed");
        return;
    }
    mutedImageView->SetSrc(mutedImageSrc);
}

void VideoView::FormatTime(uint32_t inSeconds, char *outBuffer, uint8_t bufferLength)
{
    if (inSeconds >= (PanelView::MAX_HOURS * PanelView::SECONDS_PER_HOUR)) {
        HILOG_ERROR(HILOG_MODULE_ACE, "input duration time exception");
        return;
    }
    const uint8_t minBufferLength = 6;  // xx:xx
    const uint8_t minBufferLength2 = 9; // xx:xx:xx
    if (outBuffer == nullptr) {
        return;
    }
    uint8_t hours = inSeconds / PanelView::SECONDS_PER_HOUR;
    uint32_t remainSeconds = inSeconds % PanelView::SECONDS_PER_HOUR;
    uint8_t minutes = remainSeconds / PanelView::SECONDS_PER_MINUTE;
    uint8_t seconds = remainSeconds % PanelView::SECONDS_PER_MINUTE;
    if (hours >= PanelView::MAX_HOURS) {
        HILOG_ERROR(HILOG_MODULE_ACE, "input video length more than the max length");
        return;
    }
    if (hours == 0) {
        if (sprintf_s(outBuffer, bufferLength, "%02hhu:%02hhu", minutes, seconds) < 0) {
            HILOG_ERROR(HILOG_MODULE_ACE, "xx:xx transfer error");
            return;
        }
        outBuffer[minBufferLength - 1] = '\0';
    } else {
        if (sprintf_s(outBuffer, bufferLength, "%02hhu:%02hhu:%02hhu", hours, minutes, seconds) < 0) {
            HILOG_ERROR(HILOG_MODULE_ACE, "xx:xx:xx transfer error");
            return;
        }
        outBuffer[minBufferLength2 - 1] = '\0';
    }
}

void VideoView::CallJSFunctionWithOnePara(const jerry_value_t &callBackFunc, const int64_t inputValue)
{
    if (!jerry_value_is_function(callBackFunc)) {
        return;
    }
    jerry_value_t value = jerry_create_number(inputValue);
    jerry_value_t args[1];
    args[0] = jerry_create_object();
    /* keep "currenttime" for the legacy ACE Lite API and add "time" to align with the standard ArkUI PlaybackInfo */
    jerry_value_t result = jerryx_set_property_str(args[0], "currenttime", value);
    if (!jerry_value_is_error(result)) {
        jerry_value_t timeResult = jerryx_set_property_str(args[0], "time", value);
        jerry_release_value(timeResult);
        jerry_release_value(CallJSFunctionOnRoot(callBackFunc, args, 1));
    }
    ReleaseJerryValue(result, args[0], value, VA_ARG_END_FLAG);
}

void VideoView::SetPosterSrc(const char* posterSrc)
{
    ACE_FREE(posterSrc_);
    if (posterSrc != nullptr) {
        size_t len = strlen(posterSrc);
        posterSrc_ = static_cast<char *>(ace_malloc(len + 1));
        if (posterSrc_ != nullptr) {
            if (memcpy_s(posterSrc_, len + 1, posterSrc, len) == 0) {
                posterSrc_[len] = '\0';
            }
        }
    }
    if (posterView_ != nullptr && posterSrc_ != nullptr) {
        posterView_->SetSrc(posterSrc_);
        posterView_->SetVisible(true);
    }
}

void VideoView::ShowPoster(bool show)
{
    if (posterView_ != nullptr) {
        posterView_->SetVisible(show);
        posterView_->Invalidate();
    }
}

void VideoView::ShowPosterSynchronously()
{
    /* MUST run inside a top-level posted UI task: a click/attr-update
     * job executes inside the ui_lite input task - a live
     * TaskManager::TaskHandler - and an inline call there is reentrant
     * and silently skipped by the isHandlerRunning_ guard. ShowPoster
     * only marks the poster dirty while the caller blocks the UI
     * thread right after (player rebuild), which starves the render
     * pump: run one handler pass now so the poster is on the
     * framebuffer before the teardown opens the VO base color (blue)
     * window. The pass is period-gated (TaskExecute skips a run less
     * than 16ms ago): wait out one period first to guarantee it
     * renders - the regular pump cannot run while we hold the thread */
    constexpr uint32_t FORCE_RENDER_WAIT_US = 20000;
    ShowPoster(true);
    usleep(FORCE_RENDER_WAIT_US);
    TaskManager::GetInstance()->TaskHandler();
}
} // namespace ACELite
} // namespace OHOS

#endif // FEATURE_COMPONENT_VIDEO
