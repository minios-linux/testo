/* Disposable input device for guest recording integration tests. */
#include <errno.h>
#include <fcntl.h>
#include <linux/input.h>
#include <linux/uinput.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <unistd.h>

static void checked(int result, const char *name) {
    if (result < 0) { perror(name); exit(1); }
}
static void emit(int fd, unsigned short type, unsigned short code, int value) {
    struct input_event event = {0};
    event.type = type; event.code = code; event.value = value;
    if (write(fd, &event, sizeof(event)) != sizeof(event)) { perror("input event"); exit(1); }
}
static void sync_input(int fd) { emit(fd, EV_SYN, SYN_REPORT, 0); }
int main(int argc, char **argv) {
    if (argc != 2 || (strcmp(argv[1], "keyboard") && strcmp(argv[1], "pointer"))) return 2;
    int pointer = !strcmp(argv[1], "pointer");
    int fd = open("/dev/uinput", O_WRONLY | O_NONBLOCK | O_CLOEXEC);
    checked(fd, "open uinput");
    checked(ioctl(fd, UI_SET_EVBIT, EV_KEY), "enable keys");
    if (pointer) {
        checked(ioctl(fd, UI_SET_KEYBIT, BTN_LEFT), "left button");
        checked(ioctl(fd, UI_SET_KEYBIT, BTN_RIGHT), "right button");
        checked(ioctl(fd, UI_SET_EVBIT, EV_REL), "relative motion");
        checked(ioctl(fd, UI_SET_RELBIT, REL_X), "relative X");
        checked(ioctl(fd, UI_SET_RELBIT, REL_Y), "relative Y");
        checked(ioctl(fd, UI_SET_RELBIT, REL_WHEEL), "wheel");
        checked(ioctl(fd, UI_SET_PROPBIT, INPUT_PROP_POINTER), "pointer property");
    } else {
        for (int code = KEY_A; code <= KEY_Z; ++code)
            checked(ioctl(fd, UI_SET_KEYBIT, code), "keyboard key");
        checked(ioctl(fd, UI_SET_KEYBIT, KEY_C), "C key");
    }
    struct uinput_setup setup = {0};
    setup.id.bustype = BUS_USB; setup.id.vendor = 0x1234; setup.id.product = 0x5678;
    snprintf(setup.name, sizeof(setup.name), "ga-record-test-%s", argv[1]);
    checked(ioctl(fd, UI_DEV_SETUP, &setup), "device setup");
    checked(ioctl(fd, UI_DEV_CREATE), "device create");
    /* Allow the running GA to discover a device created after record began. */
    sleep(2);
    if (pointer) {
        emit(fd, EV_REL, REL_X, 40); emit(fd, EV_REL, REL_Y, 20); sync_input(fd);
        usleep(200000);
        emit(fd, EV_KEY, BTN_RIGHT, 1); sync_input(fd);
        usleep(200000);
        emit(fd, EV_KEY, BTN_RIGHT, 0); sync_input(fd);
        emit(fd, EV_REL, REL_WHEEL, -1); sync_input(fd);
    } else {
        emit(fd, EV_KEY, KEY_C, 1); sync_input(fd);
        emit(fd, EV_KEY, KEY_C, 2); sync_input(fd);
        usleep(100000);
        emit(fd, EV_KEY, KEY_C, 0); sync_input(fd);
    }
    sleep(1);
    checked(ioctl(fd, UI_DEV_DESTROY), "device destroy");
    close(fd);
    return 0;
}
