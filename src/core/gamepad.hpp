#pragma once
#include "core/fly_camera.hpp"
#include <vera/gamepad.hpp>

namespace engine::core {

// The camera is available immediately, including with a free mouse cursor.
// Menu temporarily assigns its controller to the editor instead.
class SceneGamepads {
    vera::input::Gamepads pads_;
    enum class Mode { Camera, Panels, SceneOnly };
    Mode mode_ = Mode::Camera;
    SDL_JoystickID owner_{};

  public:
    void deviceEvent(const SDL_Event &event) {
        pads_.deviceEvent(event);
        if (event.type == SDL_EVENT_GAMEPAD_REMOVED && event.gdevice.which == owner_)
            resetMode();
    }

    bool connected() const { return pads_.connected(); }
    SDL_Gamepad *editorPad() const { return mode_ == Mode::Panels ? pads_.find(owner_) : nullptr; }
    bool panelsHidden() const { return mode_ == Mode::SceneOnly; }

    void resetMode() {
        owner_ = 0;
        mode_ = Mode::Camera;
    }

    bool modeButton(const SDL_Event &event, bool focused) {
        if (!focused || event.type != SDL_EVENT_GAMEPAD_BUTTON_DOWN || !pads_.find(event.gbutton.which))
            return false;
        if (event.gbutton.button == SDL_GAMEPAD_BUTTON_START)
            mode_ = mode_ == Mode::Panels ? Mode::Camera : Mode::Panels;
        else if (event.gbutton.button == SDL_GAMEPAD_BUTTON_BACK)
            mode_ = panelsHidden() ? Mode::Camera : Mode::SceneOnly;
        else
            return false;
        owner_ = mode_ == Mode::Camera ? 0 : event.gbutton.which;
        return true;
    }

    int speedStep(const SDL_Event &event, bool enabled) const {
        if (!enabled || mode_ == Mode::Panels || event.type != SDL_EVENT_GAMEPAD_BUTTON_DOWN ||
            !pads_.find(event.gbutton.which))
            return 0;
        if (event.gbutton.button == SDL_GAMEPAD_BUTTON_DPAD_UP) return 1;
        if (event.gbutton.button == SDL_GAMEPAD_BUTTON_DPAD_DOWN) return -1;
        return 0;
    }

    bool step(FlyCamera &camera, double dt, bool enabled) const {
        const auto input = pads_.poll(enabled && mode_ != Mode::Panels);
        if (!input.active() || dt <= 0.) return false;
        camera.turn(2.5 * dt * input.look.x, 2.0 * dt * input.look.y);
        camera.move(-input.move.y, input.move.x, input.lift, input.fast, dt);
        return true;
    }
};

} // namespace engine::core
