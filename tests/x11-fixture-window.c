#include <X11/Xlib.h>
#include <X11/Xutil.h>

int main(void)
{
    Display *display = XOpenDisplay(NULL);
    if (!display) return 1;
    int screen = DefaultScreen(display);
    Window window = XCreateSimpleWindow(display,
        RootWindow(display, screen), 40, 40, 420, 280, 0,
        BlackPixel(display, screen), WhitePixel(display, screen));
    XStoreName(display, window, "MacOverview focus fixture");
    XClassHint class_hint = { .res_name = "macoverview-test",
                              .res_class = "MacOverviewTest" };
    XSetClassHint(display, window, &class_hint);
    XSelectInput(display, window, StructureNotifyMask);
    XMapWindow(display, window);
    XFlush(display);
    for (;;) {
        XEvent event;
        XNextEvent(display, &event);
        if (event.type == DestroyNotify) break;
    }
    XCloseDisplay(display);
    return 0;
}
