// pkt_gl.h — the one place that picks the platform's OpenGL header.
//
// macOS ships the legacy (GL 1.1) header as <OpenGL/gl.h>; Linux and Windows
// use <GL/gl.h>. The scene renderer is written against the fixed-function
// pipeline, which both provide.
#pragma once

#if defined(__APPLE__)
#include <OpenGL/gl.h>
#else
#include <GL/gl.h>
#endif
