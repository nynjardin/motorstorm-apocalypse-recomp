/* wheel.h -- between the player's steering wheel (wheel_sdl.cpp) and the G27 the title sees (usb_wheel.cpp). */
#pragma once

/* Buttons, in the order of the G27's report (bit k of `buttons`). */
enum : unsigned {
    WHEEL_CROSS = 0x0001, WHEEL_SQUARE = 0x0002, WHEEL_CIRCLE = 0x0004, WHEEL_TRIANGLE = 0x0008,
    WHEEL_R1 = 0x0010, WHEEL_L1 = 0x0020,           /* the paddles: right, left */
    WHEEL_R2 = 0x0040, WHEEL_L2 = 0x0080, WHEEL_SELECT = 0x0100, WHEEL_START = 0x0200, WHEEL_R3 = 0x0400, WHEEL_L3 = 0x0800,
};

struct Wheel {
    float    steering = 0;                         /* -1 (left) .. 1 */
    float    throttle = 0, brake = 0, clutch = 0;  /* 0 (released) .. 1 */
    unsigned buttons = 0;
    unsigned hat = 8;                              /* 0 up, then clockwise by eighths; 8 = released */
};

/* PORT_WHEEL=auto or <VID>:<PID>: 1 when a real wheel is asked for and SDL is in the build; its reading then
 * starts with the pads' SDL thread (cellPadInit). */
bool wheel_sdl_setup(void);
/* The wheel now (with the controller's presses added when it helps the wheel); false = not plugged in. */
bool wheel_sdl_read(Wheel& w);
/* The title reads the virtual wheel (true) or not: only then are the controller's presses taken from port 0. */
void wheel_sdl_in_use(bool in_use);
