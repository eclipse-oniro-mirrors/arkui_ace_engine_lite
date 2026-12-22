/*
 * Copyright (c) 2020 Huawei Device Co., Ltd.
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

#include "panel_view.h"
#include "graphic_config.h"
#include "ui_view_group.h"

namespace OHOS {
namespace ACELite {
/* the control panel floats over the video surface, so every view in the
 * panel tree must stay transparent: the default UIView style paints an
 * opaque black background that would cover the video picture */
static void SetTransparentBackground(UIView *view)
{
    if (view == nullptr) {
        return;
    }
    view->SetStyle(STYLE_BACKGROUND_COLOR, 0x00000000);
    view->SetStyle(STYLE_BACKGROUND_OPA, OPA_TRANSPARENT);
}

const char * const PanelView::DEFAULT_PLAY_TIME = "00:00";
const uint16_t PanelView::DEFAULT_VOLUME_VALUE = 50;
const uint16_t PanelView::DEFAULT_PANEL_HEIGHT = 51;
const uint8_t PanelView::SECONDS_PER_MINUTE = 60;
const uint16_t PanelView::MILLIONS_PER_SECOND = 1000;
const uint16_t PanelView::SECONDS_PER_HOUR = 3600;
const uint8_t PanelView::MAX_HOURS = 9;
const int64_t PanelView::MAX_SHOW_TIME = MAX_HOURS * SECONDS_PER_HOUR * MILLIONS_PER_SECOND;
const uint16_t PanelView::UPDATE_CYCLE = 250;
const uint32_t PanelView::UPDATE_CYCLE_MICRO_SECONDS = UPDATE_CYCLE * MILLIONS_PER_SECOND;
const uint16_t PanelView::DEFAULT_IMAGE_CLICK_AREA_WIDTH = 80;

PanelView::PanelView()
    : curTimeLabel_(nullptr),
      playImage_(nullptr),
      videoSlider_(nullptr),
      totalTimeLabel_(nullptr),
      mutedImage_(nullptr),
      playImageClickArea_(nullptr),
      mutedImageClickArea_(nullptr)
{
}

bool PanelView::InitView()
{
    curTimeLabel_ = new UILabel();
    playImage_ = new UIImageView();
    videoSlider_ = new UISlider();
    totalTimeLabel_ = new UILabel();
    mutedImage_ = new UIImageView();
    if (curTimeLabel_ == nullptr || playImage_ == nullptr || videoSlider_ == nullptr || totalTimeLabel_ == nullptr ||
        mutedImage_ == nullptr) {
        return false;
    }
    playImageClickArea_ = new UIViewGroup();
    mutedImageClickArea_ = new UIViewGroup();
    if ((playImageClickArea_ == nullptr) || (mutedImageClickArea_ == nullptr)) {
        return false;
    }
    /* each icon draws at its upstream size inside an enlarged transparent
       click area: ui_lite hit-tests the view rect, so the click area carries
       the touch while the visual stays small */
    playImageClickArea_->SetWidth(DEFAULT_IMAGE_CLICK_AREA_WIDTH);
    playImageClickArea_->SetHeight(DEFAULT_PANEL_HEIGHT);
    playImageClickArea_->Add(playImage_);
    mutedImageClickArea_->SetWidth(DEFAULT_IMAGE_CLICK_AREA_WIDTH);
    mutedImageClickArea_->SetHeight(DEFAULT_PANEL_HEIGHT);
    mutedImageClickArea_->Add(mutedImage_);
    /* the control panel floats over the video surface: keep the whole panel
       tree transparent — the default UIView style paints an opaque black
       background that would cover the picture (the slider is already
       transparent, see SetVideoSlider) */
    SetTransparentBackground(this);
    SetTransparentBackground(playImageClickArea_);
    SetTransparentBackground(mutedImageClickArea_);
    SetTransparentBackground(playImage_);
    SetTransparentBackground(mutedImage_);
    SetTransparentBackground(curTimeLabel_);
    SetTransparentBackground(totalTimeLabel_);
    /* add to panel & layout */
    Add(playImageClickArea_);
    Add(curTimeLabel_);
    Add(videoSlider_);
    Add(totalTimeLabel_);
    Add(mutedImageClickArea_);
    LayoutChildren();
    return true;
}


PanelView::~PanelView()
{
    ACE_DELETE(curTimeLabel_);
    ACE_DELETE(playImage_);
    ACE_DELETE(playImageClickArea_);
    ACE_DELETE(videoSlider_);
    ACE_DELETE(totalTimeLabel_);
    ACE_DELETE(mutedImage_);
    ACE_DELETE(mutedImageClickArea_);
}

const UILabel *PanelView::GetCurTimeText() const
{
    return curTimeLabel_;
}

const UIImageView *PanelView::GetVideoPlayImage() const
{
    return playImage_;
}

const UISlider *PanelView::GetVideoSlider() const
{
    return videoSlider_;
}

const UILabel *PanelView::GetVideoTotalTimeText() const
{
    return totalTimeLabel_;
}

const UIImageView *PanelView::GetVideoMutedImage() const
{
    return mutedImage_;
}

const UIView *PanelView::GetVideoPlayImageClickArea() const
{
    return playImageClickArea_;
}

const UIView *PanelView::GetVideoMutedImageClickArea() const
{
    return mutedImageClickArea_;
}


void PanelView::SetImageInPanel(
    UIImageView *image,
    int16_t imageWidth,
    int16_t imageHeight,
    const ImageInfo* imageSrc)
{
    if (image == nullptr || imageSrc == nullptr) {
        return;
    }
    image->SetSrc(imageSrc);
    image->SetWidth(imageWidth);
    image->SetHeight(imageHeight);
    UIView* clickArea = image->GetParent();
    if (clickArea != nullptr) {
        /* center the upstream-size icon inside the enlarged click area */
        constexpr int16_t CENTER_DIVISOR = 2;
        image->SetPosition((clickArea->GetWidth() - imageWidth) / CENTER_DIVISOR,
                           (clickArea->GetHeight() - imageHeight) / CENTER_DIVISOR);
    }
}

void PanelView::SetTextInPanel(UILabel *label)
{
    if (label == nullptr) {
        return;
    }
    label->SetLineBreakMode(UILabel::LINE_BREAK_ADAPT);
    uint8_t fontSize = 18;
    label->SetFont(DEFAULT_VECTOR_FONT_FILENAME, fontSize);
    label->SetText(DEFAULT_PLAY_TIME);
}

void PanelView::SetVideoSlider(int32_t durationSec)
{
    if (videoSlider_ == nullptr || curTimeLabel_ == nullptr || totalTimeLabel_ == nullptr ||
        playImage_ == nullptr || mutedImage_ == nullptr) {
        return;
    }
    const int8_t sliderWidth = 5; // default slider width
    const int8_t knobWidth = 18;  // default knob width
    const int8_t defaultBorderRadius = 0;
    const int8_t hundred = 100;
    const int8_t margin = 75;
    int16_t visibleHeight = 30;
    const int8_t knobRadius = 10;
    const int8_t miniVisibleWidth = 100;
    int16_t visibleWidth = (GetWidth() - (curTimeLabel_->GetWidth()) - (totalTimeLabel_->GetWidth()) -
                            (playImage_->GetWidth()) - (mutedImage_->GetWidth()) - margin);
    if (visibleWidth < miniVisibleWidth) {
        visibleWidth = miniVisibleWidth;
    }
    /* use the real duration as the slider range so the progress bar can fill up to the end */
    const int32_t rangeMax = (durationSec > 0) ? durationSec : static_cast<int32_t>(hundred);
    videoSlider_->SetHeight(visibleHeight);
    videoSlider_->SetWidth(visibleWidth);
    videoSlider_->SetRange(rangeMax, 0);
    videoSlider_->SetValue(0);
    /* The valid rect of a slider is both its hit area and its drawing area
     * (ui_lite overwrites the progress size with it), so a thin track would
     * also be a thin touch target. Keep the track thin (it is only 5 pixels
     * on a small screen) and let the video view take the touches of the
     * whole control panel row, see VideoView::HandleProgressTouch. */
    videoSlider_->SetValidHeight(sliderWidth);
    videoSlider_->SetValidWidth(visibleWidth - knobWidth);
    videoSlider_->SetKnobWidth(knobWidth);
    videoSlider_->SetSliderRadius(defaultBorderRadius, defaultBorderRadius);
    videoSlider_->SetKnobRadius(knobRadius);
    const uint8_t alpha = OPA_OPAQUE;
    /* set videoSlider_ background color */
    videoSlider_->SetBackgroundStyle(STYLE_BACKGROUND_COLOR, Color::White().full);
    videoSlider_->SetBackgroundStyle(STYLE_BACKGROUND_OPA, alpha);
    /* the slider view draws its own background over the whole view, which
     * shows up as a black bar under the video: keep it transparent, only the
     * track itself is drawn */
    videoSlider_->SetStyle(STYLE_BACKGROUND_COLOR, 0x00000000);
    videoSlider_->SetStyle(STYLE_BACKGROUND_OPA, 0);
    /* set videoSlider_ selected color */
    videoSlider_->SetForegroundStyle(STYLE_BACKGROUND_COLOR, Color::Green().full);
    videoSlider_->SetForegroundStyle(STYLE_BACKGROUND_OPA, alpha);
}
} // namespace ACELite
} // namespace OHOS

#endif // FEATURE_COMPONENT_VIDEO
