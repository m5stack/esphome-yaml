/*
 * SPDX-FileCopyrightText: 2026 M5Stack Technology CO LTD
 *
 * SPDX-License-Identifier: MIT
 */
#include "view.h"
#include <LauncherTitleFont.h>
#include <UiMontserrat24.h>
#include <UiMontserrat28.h>
#include <UiMontserrat36.h>
#include <algorithm>
#include <apps/common/dialog_panel.h>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <new>

namespace view {
namespace {

using namespace mcui::core;
using namespace mcui::kit;
using namespace mcui::render;

constexpr int16_t RowWidth           = 374;
constexpr int16_t RowHeight          = 119;
constexpr int16_t RowGap             = 21;
constexpr int16_t SwitchWidth        = 80;
constexpr int16_t SwitchHeight       = 44;
constexpr int16_t SwitchLeft         = RowWidth - SwitchWidth - 36;
constexpr int16_t SwitchTop          = (RowHeight - SwitchHeight) / 2;
constexpr size_t SwitchPixels        = SwitchWidth * SwitchHeight;
constexpr int16_t TimeWidth          = 120;
constexpr int16_t TimeHeight         = UiMontserrat36.line_height;
constexpr size_t TimePixels          = TimeWidth * TimeHeight;
constexpr int16_t DialogButtonWidth  = 148;
constexpr int16_t DialogButtonHeight = 63;
constexpr int16_t DialogButtonGap    = 36;
constexpr auto Black                 = Color::FromHex(0x000000);
constexpr auto White                 = Color::FromHex(0xffffff);
constexpr auto Gray                  = Color::FromHex(0x4c4c4c);
constexpr auto ScrollId              = HashId("alarms-scroll");
constexpr auto AddId                 = HashId("alarms-add");
constexpr auto DeleteId              = HashId("alarms-delete");
constexpr auto CancelId              = HashId("alarms-cancel");
constexpr ScrollConfig ListScroll{.deceleration = 6.0f, .min_velocity = 5.0f, .max_overscroll = 40.0f};

void centerText(Canvas& canvas, uint32_t id, const Rect& rect, const char* text, const BitmapFont& font, Color color)
{
    const auto size = font.MeasureText(text, std::strlen(text));
    canvas.Text(id,
                {int16_t(rect.x + (rect.width - size.width) / 2), int16_t(rect.y + (rect.height - size.height) / 2)},
                text, font, color);
}

void paintSwitch(Canvas& canvas, WidgetId id, const Rect& rect, float t)
{
    constexpr auto off = Color::FromHex(0x3a3a3a);
    constexpr auto on  = Color::FromHex(0x53bd65);
    const auto lerp    = [t](uint8_t a, uint8_t b) { return uint8_t(std::lround(std::lerp(float(a), float(b), t))); };
    canvas.RoundRect(SubDrawId(id, 0), rect, 22,
                     Color::FromRgb(lerp(off.r, on.r), lerp(off.g, on.g), lerp(off.b, on.b)));
    const auto x = int16_t(rect.x + 3 + std::lround((rect.width - rect.height) * t));
    canvas.RoundRect(SubDrawId(id, 1), {x, int16_t(rect.y + 3), 38, 38}, 19, White);
}

}  // namespace

void AlarmClockView::drawSwitch(Canvas& canvas, WidgetId id, const Rect& rect, const SwitchProps&,
                                const ToggleableResult& state, const Theme&, void* data)
{
    const auto& view   = *static_cast<AlarmClockView*>(data);
    const auto* scroll = view._state.Find(ScrollId);
    const auto t       = state.visual_position;
    if (view._row_details && (t == 0 || t == 1) && (!view._touch_down || (scroll && scroll->scroll.dragging))) {
        const auto* pixels = view._row_details.get() + (t == 1 ? SwitchPixels : 0);
        canvas.BlitSurface(id,
                           SurfaceView::FromRgb565(pixels, SwitchWidth, SwitchHeight, SwitchWidth, view._caps.format),
                           {rect.x, rect.y});
    } else {
        paintSwitch(canvas, id, rect, t);
    }
}

AlarmClockView::AlarmClockView(model::AlarmClock& alarmClock)
    : _alarm_clock(alarmClock),
      _caps(GetHAL().getMooncakeDisplay().Caps()),
      _screen{0, 0, _caps.width, _caps.height},
      _gesture({_caps.width, _caps.height}, {.drag_threshold_px = 10, .long_press_ms = 400}),
      _state(_slots.data(), _slots.size()),
      _hits{HitRegistry(_hit_storage[0].data(), HitCount), HitRegistry(_hit_storage[1].data(), HitCount)},
      _strip(size_t(_caps.width) * StripRows),
      _list(_commands.data(), _commands.size()),
      _compositor(GetHAL().getMooncakeDisplay(), _rasterizer,
                  {.mode              = RenderMode::kPartialStrip,
                   .primary_surface   = {_strip.data(), _caps.width, StripRows, _caps.width, _caps.format},
                   .prev_cmd_storage  = _previous.data(),
                   .prev_cmd_capacity = _previous.size(),
                   .dirty_config      = {.full_frame_threshold_percent = 95}})
{
    _cached_times.fill(UINT16_MAX);
    _capsule.reset(new (std::nothrow) uint16_t[RowWidth * RowHeight]);
    if (_capsule) {
        DrawCmd cmd;
        DisplayList list(&cmd, 1);
        const Rect bounds{0, 0, RowWidth, RowHeight};
        Canvas canvas(list, bounds);
        canvas.RoundRect(1, bounds, RowHeight / 2, Gray);
        if (RenderToSurface(_rasterizer, {_capsule.get(), RowWidth, RowHeight, RowWidth, _caps.format}, list, Black) !=
            RenderStatus::kOk) {
            _capsule.reset();
        }
    }
    _row_details.reset(new (std::nothrow) uint16_t[2 * SwitchPixels + _cached_times.size() * TimePixels]);
    if (_row_details) {
        std::array<DrawCmd, 2> commands;
        DisplayList list(commands.data(), commands.size());
        const Rect bounds{0, 0, SwitchWidth, SwitchHeight};
        for (int state = 0; state < 2; ++state) {
            list.Clear();
            Canvas canvas(list, bounds);
            paintSwitch(canvas, 1, bounds, float(state));
            const Surface surface{_row_details.get() + state * SwitchPixels, SwitchWidth, SwitchHeight, SwitchWidth,
                                  _caps.format};
            if (RenderToSurface(_rasterizer, surface, list, Gray) != RenderStatus::kOk) {
                _row_details.reset();
                break;
            }
        }
    }
}

void AlarmClockView::resetPointer()
{
    _gesture.Reset();
    _scroll_indicator.reset();
    _touch_down       = false;
    _wait_for_release = true;
    for (auto& slot : _slots) {
        slot.pressed      = false;
        slot.press_source = PressSource::kNone;
        if (slot.scroll.dragging || slot.scroll.active) slot.scroll.EndDrag(0);
    }
    _needs_frame = true;
}

void AlarmClockView::step(int direction)
{
    if (_touch_down || _delete_id >= 0) return;
    if (_adding) {
        cancelRollerMotion();
        const int minutes = (_add_values[0] * 60 + _add_values[1] + direction + 1440) % 1440;
        _add_values = {minutes / 60, minutes % 60};
        for (int i = 0; i < 2; ++i) _rollers[i].SnapTo(_add_values[i], RollerRowHeight);
    } else {
        auto& scroll = _state.GetOrCreate(ScrollId)->scroll;
        scroll.EndDrag(0);
        scroll.offset = std::clamp(scroll.offset + direction * (RowHeight + RowGap), scroll.min_offset, scroll.max_offset);
    }
    _needs_frame = true;
}

void AlarmClockView::update()
{
    auto& hal      = GetHAL();
    const auto now = hal.millis();
    if (hal.refreshMooncakeFrameIfNeeded(_compositor)) {
        if (_adding) cancelRollerMotion();
        resetPointer();
    }

    const auto touch = hal.getTouchPoint();
    if (touch.num == 0) _wait_for_release = false;
    const bool down      = touch.num > 0 && !_wait_for_release;
    const Point position = down ? Point{int16_t(touch.x), int16_t(touch.y)} : _position;
    const bool changed   = down != _touch_down || (down && (position.x != _position.x || position.y != _position.y));
    const auto dt        = now - _last_frame;
    const bool animating = _state.HasActiveAnimations() || _scroll_indicator.needsFrame(now) ||
                           (_adding && std::any_of(_rollers.begin(), _rollers.end(), [](const auto& roller) {
                                return roller.IsActive() && !roller.dragging;
                            }));
    if (!changed && !_needs_frame && ((!animating && !down) || dt < 16)) return;

    const InputEvent input{
        down ? (_touch_down ? InputEventType::kPointerMove : InputEventType::kPointerDown) : InputEventType::kPointerUp,
        now, position};
    GestureEvent gestures[2]{};
    auto count = changed ? _gesture.ProcessPointer(input, gestures, std::size(gestures)) : 0;
    if (count == 0 && down && !_adding && _delete_id < 0) {
        count = _gesture.Tick(now, gestures, std::size(gestures));
    }

    _touch_down  = down;
    _position    = position;
    _last_frame  = now;
    _needs_frame = false;
    const auto* gesture =
        count ? &gestures[gestures[0].type == GestureType::kLongPressProgress ? count - 1 : 0] : nullptr;
    render(changed ? &input : nullptr, gesture, std::min(dt, uint32_t{40}));
}

void AlarmClockView::render(const InputEvent* input, const GestureEvent* gesture, uint32_t dt)
{
    _list.Clear();
    Canvas canvas(_list, _screen);
    const Theme theme{.bg = Black, .gap = 0, .animate_widgets = true};
    const StyleHooks styles{
        .draw_button = drawButton, .draw_switch = drawSwitch, .user_data = this, .draw_roller = drawRoller};
    _state.BeginFrame(++_frame);
    const bool was_animating = _state.HasActiveAnimations();
    _state.StepAll(dt, theme.motion_spring, ListScroll);
    auto& next = _hits[1 - _active_hits];
    next.Clear();
    const bool deleting = _delete_id >= 0;
    const Rect layout   = _adding ? Rect{0, 0, _screen.width, 480} : _screen;
    PageBuilder page({.canvas      = &canvas,
                      .viewport    = layout,
                      .state_store = &_state,
                      .prev_hits   = &_hits[_active_hits],
                      .next_hits   = &next,
                      .input       = deleting ? nullptr : input,
                      .gesture     = deleting ? nullptr : gesture,
                      .dt_ms       = dt,
                      .theme       = &theme,
                      .styles      = &styles});
    page.ClearBackground();
    if (_adding) {
        drawAdd(page, canvas);
    } else {
        drawList(page);
        if (!_adding && _delete_id < 0) {
            const auto* slot = _state.Find(ScrollId);
            _scroll_indicator.draw(_list, _screen, ScrollId, slot ? &slot->scroll : nullptr, _last_frame);
        }
        if (_delete_id >= 0) {
            const int16_t x = (_screen.width - 2 * DialogButtonWidth - DialogButtonGap) / 2;
            const int16_t y = _screen.height / 2 + 5;
            PageBuilder dialog({.canvas      = &canvas,
                                .viewport    = {x, y, 2 * DialogButtonWidth + DialogButtonGap, DialogButtonHeight},
                                .state_store = &_state,
                                .prev_hits   = &_hits[_active_hits],
                                .next_hits   = &next,
                                .input       = deleting ? input : nullptr,
                                .dt_ms       = dt,
                                .z_layer     = 1,
                                .theme       = &theme,
                                .styles      = &styles});
            drawDelete(dialog, canvas);
        }
    }
    _active_hits = 1 - _active_hits;
    if (was_animating && !_state.HasActiveAnimations()) _needs_frame = true;
    _compositor.RenderFrame(_list);
}

void AlarmClockView::drawCapsule(Canvas& canvas, uint32_t id, const Rect& bounds, bool pressed)
{
    if (_capsule && !pressed) {
        canvas.BlitSurface(id, SurfaceView::FromRgb565(_capsule.get(), RowWidth, RowHeight, RowWidth, _caps.format),
                           {bounds.x, bounds.y});
    } else {
        canvas.RoundRect(id, bounds, RowHeight / 2, pressed ? Color::FromHex(0x404040) : Gray);
    }
}

void AlarmClockView::drawTime(Canvas& canvas, uint32_t id, const Rect& bounds, int alarm_id,
                              model::AlarmClock::Time24 time, bool pressed)
{
    const Point position{int16_t(bounds.x + 49), int16_t(bounds.y + (RowHeight - TimeHeight) / 2)};
    const auto key = uint16_t(time.hour * 60 + time.minute);
    char label[8];
    const auto format = [&] {
        std::snprintf(label, sizeof(label), "%02u:%02u", unsigned(time.hour), unsigned(time.minute));
    };
    if (_row_details && !pressed && alarm_id >= 0 && size_t(alarm_id) < _cached_times.size()) {
        auto* pixels = _row_details.get() + 2 * SwitchPixels + alarm_id * TimePixels;
        auto& cached = _cached_times[alarm_id];
        if (cached != key) {
            format();
            DrawCmd cmd;
            DisplayList list(&cmd, 1);
            Canvas glyphs(list, {0, 0, TimeWidth, TimeHeight});
            glyphs.Text(1, {0, 0}, label, UiMontserrat36, White);
            if (RenderToSurface(_rasterizer, {pixels, TimeWidth, TimeHeight, TimeWidth, _caps.format}, list, Gray) ==
                RenderStatus::kOk) {
                cached = key;
            }
        }
        if (cached == key) {
            canvas.BlitSurface(id, SurfaceView::FromRgb565(pixels, TimeWidth, TimeHeight, TimeWidth, _caps.format),
                               position, key);
            return;
        }
    }
    format();
    canvas.Text(id, position, label, UiMontserrat36, White);
}

void AlarmClockView::drawButton(Canvas& canvas, WidgetId id, const Rect& rect, const ButtonProps& props,
                                const ClickableResult& state, const Theme&, void* data)
{
    auto& view      = *static_cast<AlarmClockView*>(data);
    const bool ok   = props.variant == ButtonVariant::kPrimary;
    const bool list = props.id == AddId;
    const auto fill = ok                     ? Color::FromHex(0x4ad78c)
                      : props.id == DeleteId ? Color::FromHex(0xea5858)
                                             : Color::FromHex(0x515151);
    if (list) {
        view.drawCapsule(canvas, SubDrawId(id, 0), rect, state.pressed);
    } else {
        auto color = fill;
        if (state.pressed) {
            color = Color::FromRgb(fill.r * 7 / 8, fill.g * 7 / 8, fill.b * 7 / 8);
        }
        canvas.RoundRect(SubDrawId(id, 0), rect, rect.height / 2, color);
    }
    centerText(canvas, SubDrawId(id, 1), rect, props.label, ok || list ? UiMontserrat28 : UiMontserrat24,
               ok ? Color::FromHex(0x0f5831) : White);
}

void AlarmClockView::drawList(PageBuilder& page)
{
    const int16_t left = (_screen.width - RowWidth) / 2;
    bool add           = false;
    int long_pressed   = -1;
    page.ScrollView({.id = ScrollId, .gap = 0, .show_scrollbar = false, .scroll_config = ListScroll}, [&] {
        page.Spacer(36);
        page.CustomCanvas({.id = 1, .height = 27}, [](Canvas& canvas, const Rect& rect, WidgetId id) {
            centerText(canvas, id, rect, "Alarms", LauncherTitleFont, White);
        });
        page.Spacer(25);
        _alarm_clock.forEachAlarm([&](int alarm_id, model::AlarmClock::Alarm& alarm) {
            const WidgetId row_id    = CombineId(0xA0, uint32_t(alarm_id));
            const WidgetId switch_id = CombineId(0xA1, uint32_t(alarm_id));
            page.HStack({.gap = 0, .height = RowHeight}, [&] {
                page.Spacer(left);
                page.ZStack({.gap = 0, .width = RowWidth, .height = RowHeight}, [&] {
                    page.CustomInteractive(
                        {.id = row_id, .focusable = false, .width = RowWidth, .height = RowHeight},
                        [&](Canvas* canvas, const CustomInteraction& item) {
                            const auto state = UpdateClickable({row_id, item.hit_rect}, item.slot, item.input,
                                                               item.gesture, item.dt_ms, false);
                            if (!canvas) return;
                            drawCapsule(*canvas, SubDrawId(row_id, 0), item.rect, state.pressed);
                            drawTime(*canvas, SubDrawId(row_id, 1), item.rect, alarm_id, alarm.time(), state.pressed);
                            const Rect switch_rect{int16_t(item.rect.x + SwitchLeft), int16_t(item.rect.y + SwitchTop),
                                                   SwitchWidth, SwitchHeight};
                            const auto* event = item.gesture;
                            if (event && event->type == GestureType::kLongPress &&
                                item.hit_rect.Contains({event->start_pos.x, event->start_pos.y, 1, 1}) &&
                                !switch_rect.Contains({event->start_pos.x, event->start_pos.y, 1, 1})) {
                                long_pressed = alarm_id;
                            }
                        });
                    page.HStack({.gap = 0, .width = RowWidth, .height = RowHeight}, [&] {
                        page.Spacer(SwitchLeft);
                        page.VStack({.gap = 0, .width = SwitchWidth, .height = RowHeight}, [&] {
                            page.Spacer(SwitchTop);
                            bool enabled     = alarm.enabled();
                            const auto state = page.Switch({.id     = switch_id,
                                                            .value  = Binding<bool>::FromPointer(&enabled),
                                                            .width  = SwitchWidth,
                                                            .height = SwitchHeight});
                            if (state.changed) _alarm_clock.setAlarmEnabled(alarm_id, enabled);
                        });
                    });
                });
            });
            page.Spacer(RowGap);
        });
        page.HStack({.gap = 0, .height = RowHeight}, [&] {
            page.Spacer(left);
            add = page.Button({.id = AddId, .label = "Add", .width = RowWidth, .height = RowHeight}).clicked;
        });
        page.Spacer(72);
    });
    if (long_pressed >= 0 && _delete_id < 0) {
        _delete_id = long_pressed;
        resetPointer();
    } else if (add) {
        openAdd();
    }
}

void AlarmClockView::drawDelete(PageBuilder& page, Canvas& canvas)
{
    canvas.SetLayer(1);
    const auto panel = drawDialogPanel(canvas, 2, _screen);
    canvas.Text(3, {int16_t(panel.x + 52), int16_t(panel.y + 43)}, "Delete this alarm?", LauncherTitleFont, White);
    bool confirm = false;
    bool cancel  = false;
    page.HStack({.gap = DialogButtonGap, .height = DialogButtonHeight}, [&] {
        confirm =
            page.Button({.id = DeleteId, .label = "Delete", .width = DialogButtonWidth, .height = DialogButtonHeight})
                .clicked;
        cancel =
            page.Button({.id = CancelId, .label = "Cancel", .width = DialogButtonWidth, .height = DialogButtonHeight})
                .clicked;
    });
    if (confirm || cancel) {
        if (confirm) _alarm_clock.removeAlarm(_delete_id);
        _delete_id = -1;
        resetPointer();
        const auto scroll = _state.Find(ScrollId)->scroll;
        _state.Clear();
        _state.GetOrCreate(ScrollId)->scroll = scroll;
    }
}

void AlarmClockView::openAdd()
{
    _adding     = true;
    _add_values = {7, 0};
    _rollers    = {};
    resetPointer();
    _state.Clear();
}

void AlarmClockView::closeAdd()
{
    _adding = false;
    resetPointer();
    _state.Clear();
}

}  // namespace view
