/* click X Y [BUTTON]: move the pointer and click, via XTest */
#include <X11/Xlib.h>
#include <X11/extensions/XTest.h>
#include <stdio.h>
#include <stdlib.h>
#include <unistd.h>
int main (int argc, char **argv)
{
  Display *d;
  int button = argc > 3 ? atoi (argv[3]) : 1;
  if (argc < 3 || (d = XOpenDisplay (NULL)) == NULL) { fprintf (stderr, "usage: click X Y [BUTTON]\n"); return 2; }
  XTestFakeMotionEvent (d, -1, atoi (argv[1]), atoi (argv[2]), 0);
  XFlush (d); usleep (100000);
  XTestFakeButtonEvent (d, button, True, 0);
  XTestFakeButtonEvent (d, button, False, 0);
  XFlush (d);
  XCloseDisplay (d);
  return 0;
}
