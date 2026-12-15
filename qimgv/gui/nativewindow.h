#pragma once

class QWidget;

// Creates the native window of a top-level widget, as the first show() or setWindowState() would otherwise do
// by itself. Call it right before the first of those; it does nothing once there is a window.
//
// On Windows that is the place to settle two things Qt gets wrong for us:
//
//   - Adding the first QOpenGLWidget, which is what plays a video, to a window made for plain painting has Qt
//     close the window and open another: qimgv visibly blinked shut and reopened on the first video. Since
//     Qt 6.8 the kind of window is all that matters there, so this asks for one made for OpenGL. A hidden
//     QOpenGLWidget in the window would ask for the same, and did, but also has Qt draw everything through
//     OpenGL from the start. For that it loads the graphics driver, which holds the window up by around
//     250 ms, and images do not need it.
//   - Qt also looks up the graphics cards through Direct3D 9, for a workaround hardly any PC needs. That loads
//     the driver as well, another 100 ms. See needsGLScreenWorkaround().
void createNativeWindow(QWidget *widget);
