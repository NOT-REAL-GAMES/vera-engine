#include "core/fly_camera.hpp"
#include "core/gamepad.hpp"
#include <SDL3/SDL.h>
#include <cmath>
#include <cstdio>
#include <stdexcept>

namespace {
using namespace engine::core;

void check(bool ok, const char *why) {
    if (!ok) throw std::runtime_error(why);
}

bool near(double a, double b) { return std::abs(a - b) < 1e-4; }

void testCamera() {
    SDL_VirtualJoystickDesc desc{};
    SDL_INIT_INTERFACE(&desc);
    desc.type = SDL_JOYSTICK_TYPE_GAMEPAD;
    desc.naxes = SDL_GAMEPAD_AXIS_COUNT;
    desc.nbuttons = SDL_GAMEPAD_BUTTON_COUNT;
    desc.name = "Vera Engine camera test";
    auto id = SDL_AttachVirtualJoystick(&desc);
    check(id && SDL_InitSubSystem(SDL_INIT_GAMEPAD), "gamepad initialization failed");
    SceneGamepads pads;
    auto pump = [&](bool enabled = true) {
        int steps = 0;
        SDL_Event e;
        while (SDL_PollEvent(&e)) {
            // Only the virtual controller participates, even on a handheld.
            if ((e.type == SDL_EVENT_GAMEPAD_ADDED || e.type == SDL_EVENT_GAMEPAD_REMOVED) &&
                e.gdevice.which == id)
                pads.deviceEvent(e);
            if ((e.type == SDL_EVENT_GAMEPAD_BUTTON_DOWN || e.type == SDL_EVENT_GAMEPAD_BUTTON_UP) &&
                e.gbutton.which == id) {
                pads.modeButton(e, enabled);
                steps += pads.speedStep(e, enabled);
            }
        }
        return steps;
    };
    pump();
    check(SDL_GetGamepadFromID(id), "missed controller present at startup");
    auto *stick = SDL_GetGamepadJoystick(SDL_GetGamepadFromID(id));
    auto axis = [&](SDL_GamepadAxis a, Sint16 value) {
        check(SDL_SetJoystickVirtualAxis(stick, a, value), "could not set axis");
    };
    auto button = [&](SDL_GamepadButton b, bool down) {
        check(SDL_SetJoystickVirtualButton(stick, b, down), "could not set button");
    };
    // Virtual triggers use the signed joystick range before SDL remaps them.
    axis(SDL_GAMEPAD_AXIS_LEFT_TRIGGER, SDL_JOYSTICK_AXIS_MIN);
    axis(SDL_GAMEPAD_AXIS_RIGHT_TRIGGER, SDL_JOYSTICK_AXIS_MIN);
    axis(SDL_GAMEPAD_AXIS_LEFTX, 2200);
    axis(SDL_GAMEPAD_AXIS_RIGHTY, -3200);
    pump();
    FlyCamera camera;
    check(!pads.step(camera, .1, true), "stick drift interrupted route");
    button(SDL_GAMEPAD_BUTTON_LEFT_STICK, true);
    pump();
    check(!pads.step(camera, .1, true), "boost alone interrupted route");
    button(SDL_GAMEPAD_BUTTON_LEFT_STICK, false);
    for (auto key : {SDL_GAMEPAD_BUTTON_DPAD_UP, SDL_GAMEPAD_BUTTON_DPAD_DOWN}) {
        button(key, true);
        check(pump() == (key == SDL_GAMEPAD_BUTTON_DPAD_UP ? 1 : -1), "wrong speed increment");
        check(!pads.step(camera, .1, true), "speed change interrupted route");
        button(key, false);
        check(pump() == 0, "button release changed speed");
    }

    axis(SDL_GAMEPAD_AXIS_LEFTX, 16384);
    axis(SDL_GAMEPAD_AXIS_RIGHTY, 0);
    axis(SDL_GAMEPAD_AXIS_RIGHTX, 16384);
    button(SDL_GAMEPAD_BUTTON_DPAD_UP, true);
    check(pump(false) == 0 && !pads.step(camera, .1, false), "controller active without focus");
    check(camera.position == glm::dvec3(0) && !camera.yaw && !camera.pitch, "disabled input moved camera");
    button(SDL_GAMEPAD_BUTTON_DPAD_UP, false);
    axis(SDL_GAMEPAD_AXIS_LEFTX, 0);
    pump();
    const double half = (16384.0 / 32767 - .15) / .85;
    check(pads.step(camera, .1, true) && near(camera.yaw, 2.5 * .1 * half * half), "fine look response");
    FlyCamera split;
    pads.step(split, .04, true);
    pads.step(split, .06, true);
    check(near(camera.yaw, split.yaw), "look depends on frame rate");
    axis(SDL_GAMEPAD_AXIS_RIGHTX, 0);
    axis(SDL_GAMEPAD_AXIS_RIGHTY, SDL_JOYSTICK_AXIS_MIN);
    pump();
    check(pads.step(camera, .1, true) && near(camera.pitch, .2), "right stick up did not look up");

    axis(SDL_GAMEPAD_AXIS_RIGHTY, 0);
    axis(SDL_GAMEPAD_AXIS_LEFTY, -16384);
    pump();
    const auto forward = camera.forward();
    check(pads.step(camera, .1, true) && glm::length(camera.position - forward * (camera.speed * .1 * half)) < 1e-4,
          "partial movement did not follow camera");
    camera = {};
    axis(SDL_GAMEPAD_AXIS_LEFTX, SDL_JOYSTICK_AXIS_MAX);
    axis(SDL_GAMEPAD_AXIS_LEFTY, SDL_JOYSTICK_AXIS_MIN);
    pump();
    check(pads.step(camera, .1, true) && camera.position.x > 0 && camera.position.z < 0 &&
              near(glm::length(camera.position), camera.speed * .1),
          "diagonal movement direction or speed");
    axis(SDL_GAMEPAD_AXIS_LEFTX, 0);
    axis(SDL_GAMEPAD_AXIS_LEFTY, 0);
    axis(SDL_GAMEPAD_AXIS_RIGHT_TRIGGER, SDL_JOYSTICK_AXIS_MAX);
    button(SDL_GAMEPAD_BUTTON_LEFT_STICK, true);
    pump();
    check(pads.step(camera, .1, true) && near(camera.position.y, camera.speed * camera.fastMultiplier * .1),
          "boosted ascent");
    button(SDL_GAMEPAD_BUTTON_LEFT_STICK, false);
    axis(SDL_GAMEPAD_AXIS_RIGHT_TRIGGER, SDL_JOYSTICK_AXIS_MIN);
    axis(SDL_GAMEPAD_AXIS_LEFT_TRIGGER, SDL_JOYSTICK_AXIS_MAX);
    pump();
    const double height = camera.position.y;
    check(pads.step(camera, .1, true) && near(camera.position.y, height - camera.speed * .1), "descent");

    auto tap = [&](SDL_GamepadButton key, bool focused = true) {
        button(key, true);
        pump(focused);
        button(key, false);
        pump(focused);
    };
    tap(SDL_GAMEPAD_BUTTON_BACK);
    check(pads.panelsHidden() && pads.step(camera, .1, true), "View did not leave camera active");
    tap(SDL_GAMEPAD_BUTTON_BACK);
    check(!pads.panelsHidden(), "View did not restore panels");
    tap(SDL_GAMEPAD_BUTTON_START, false);
    check(!pads.editorPad(), "unfocused Menu press changed navigation");
    tap(SDL_GAMEPAD_BUTTON_START);
    check(pads.editorPad() == SDL_GetGamepadFromID(id), "Menu did not enable panel navigation");
    button(SDL_GAMEPAD_BUTTON_DPAD_DOWN, true);
    check(pump() == 0 && !pads.step(camera, .1, true), "panel navigation changed camera");
    button(SDL_GAMEPAD_BUTTON_DPAD_DOWN, false);
    tap(SDL_GAMEPAD_BUTTON_START);
    check(!pads.editorPad() && pads.step(camera, .1, true), "Menu did not return to camera");
    tap(SDL_GAMEPAD_BUTTON_START);
    check(SDL_DetachVirtualJoystick(id), "disconnect failed");
    pump();
    check(!pads.connected() && !pads.editorPad(), "disconnected pad kept editor focus");
    check(!SDL_GetGamepadFromID(id) && !pads.step(camera, .1, true), "stuck input after removal");
    id = SDL_AttachVirtualJoystick(&desc);
    pump();
    check(id && SDL_GetGamepadFromID(id), "missed hotplug");
    stick = SDL_GetGamepadJoystick(SDL_GetGamepadFromID(id));
    axis(SDL_GAMEPAD_AXIS_LEFTX, SDL_JOYSTICK_AXIS_MIN);
    pump();
    const double x = camera.position.x;
    check(pads.step(camera, .1, true) && camera.position.x < x, "replacement pad did not move camera");
    tap(SDL_GAMEPAD_BUTTON_BACK);
    check(SDL_DetachVirtualJoystick(id), "replacement disconnect failed");
    pump();
    check(!pads.panelsHidden(), "panels remained hidden after disconnect");
}
} // namespace

int main() try {
    SDL_SetHint(SDL_HINT_JOYSTICK_ALLOW_BACKGROUND_EVENTS, "1");
    check(SDL_Init(SDL_INIT_JOYSTICK), "joystick initialization failed");
    testCamera();
    SDL_Quit();
    return 0;
} catch (const std::exception &error) {
    std::fprintf(stderr, "%s (%s)\n", error.what(), SDL_GetError());
    SDL_Quit();
    return 1;
}
