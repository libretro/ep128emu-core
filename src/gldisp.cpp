
// ep128emu -- portable Enterprise 128 emulator
// Copyright (C) 2003-2016 Istvan Varga <istvanv@users.sourceforge.net>
// https://sourceforge.net/projects/ep128emu/
//
// This program is free software; you can redistribute it and/or modify
// it under the terms of the GNU General Public License as published by
// the Free Software Foundation; either version 2 of the License, or
// (at your option) any later version.
//
// This program is distributed in the hope that it will be useful,
// but WITHOUT ANY WARRANTY; without even the implied warranty of
// MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
// GNU General Public License for more details.
//
// You should have received a copy of the GNU General Public License
// along with this program; if not, write to the Free Software
// Foundation, Inc., 59 Temple Place, Suite 330, Boston, MA  02111-1307  USA

#include "ep128emu.hpp"
#include "system.hpp"

#define GL_GLEXT_PROTOTYPES 1

#include <FL/Fl.H>
#include <FL/gl.h>
#include <FL/Fl_Window.H>
#include <FL/Fl_Gl_Window.H>
#ifdef __APPLE__
#  include <OpenGL/glext.h>
#else
#  include <GL/glext.h>
#endif

#include "fldisp.hpp"
#include "gldisp.hpp"
#include "scale2x.hpp"
#include "pixelart_grid.hpp"
#ifdef ENABLE_GL_SHADERS
#include "omniscale_shader.hpp"
#endif

#include "scanline_filter.hpp"

#ifdef WIN32
#  include <wingdi.h>
#  include "gui/gl_compatibility_gate.hpp"
#  if defined(_MSC_VER) && !defined(__GNUC__)
typedef void (APIENTRY *PFNGLBLENDCOLORPROC)(GLclampf, GLclampf, GLclampf,
                                             GLclampf);
#  endif
#endif

#ifndef WIN32
#  define   glBlendColor_         glBlendColor
#  ifdef ENABLE_GL_SHADERS
#    define glAttachShader_       glAttachShader
#    define glCompileShader_      glCompileShader
#    define glCreateProgram_      glCreateProgram
#    define glCreateShader_       glCreateShader
#    define glDeleteProgram_      glDeleteProgram
#    define glDeleteShader_       glDeleteShader
#    define glDetachShader_       glDetachShader
#    define glGetShaderiv_        glGetShaderiv
#    define glGetUniformLocation_ glGetUniformLocation
#    define glLinkProgram_        glLinkProgram
#    define glShaderSource_       glShaderSource
#    define glUniform1f_          glUniform1f
#    define glUniform1i_          glUniform1i
#    define glUseProgram_         glUseProgram
#  endif
#else
static PFNGLBLENDCOLORPROC      glBlendColor__ = (PFNGLBLENDCOLORPROC) 0;
static inline void glBlendColor_(GLclampf r, GLclampf g, GLclampf b, GLclampf a)
{
  if (Ep128EmuGLCompat::validProc(glBlendColor__))
    glBlendColor__(r, g, b, a);
  else
    glDisable(GL_BLEND);
}
#  ifdef ENABLE_GL_SHADERS
static volatile bool  haveGLShaderFuncs = false;
static PFNGLATTACHSHADERPROC    glAttachShader_ = (PFNGLATTACHSHADERPROC) 0;
static PFNGLCOMPILESHADERPROC   glCompileShader_ = (PFNGLCOMPILESHADERPROC) 0;
static PFNGLCREATEPROGRAMPROC   glCreateProgram_ = (PFNGLCREATEPROGRAMPROC) 0;
static PFNGLCREATESHADERPROC    glCreateShader_ = (PFNGLCREATESHADERPROC) 0;
static PFNGLDELETEPROGRAMPROC   glDeleteProgram_ = (PFNGLDELETEPROGRAMPROC) 0;
static PFNGLDELETESHADERPROC    glDeleteShader_ = (PFNGLDELETESHADERPROC) 0;
static PFNGLDETACHSHADERPROC    glDetachShader_ = (PFNGLDETACHSHADERPROC) 0;
static PFNGLGETSHADERIVPROC     glGetShaderiv_ = (PFNGLGETSHADERIVPROC) 0;
static PFNGLGETUNIFORMLOCATIONPROC  glGetUniformLocation_ =
                                        (PFNGLGETUNIFORMLOCATIONPROC) 0;
static PFNGLLINKPROGRAMPROC     glLinkProgram_ = (PFNGLLINKPROGRAMPROC) 0;
static PFNGLSHADERSOURCEPROC    glShaderSource_ = (PFNGLSHADERSOURCEPROC) 0;
static PFNGLUNIFORM1FPROC       glUniform1f_ = (PFNGLUNIFORM1FPROC) 0;
static PFNGLUNIFORM1IPROC       glUniform1i_ = (PFNGLUNIFORM1IPROC) 0;
static PFNGLUSEPROGRAMPROC      glUseProgram_ = (PFNGLUSEPROGRAMPROC) 0;
static HGLRC lastShaderContext = NULL;
static bool queryGLShaderFunctions()
{
  // WGL function pointers belong to the current context and driver.
  // Do not reuse cached shader entrypoints after FLTK recreates a context.
  HGLRC currentContext = wglGetCurrentContext();
  if (!currentContext) return false;
  if (currentContext != lastShaderContext) {
    lastShaderContext=currentContext;
    haveGLShaderFuncs=false;
  }
  if (!haveGLShaderFuncs) {
    glAttachShader_ =
        (PFNGLATTACHSHADERPROC) wglGetProcAddress("glAttachShader");
    if (!Ep128EmuGLCompat::validProc(glAttachShader_))
      return false;
    glCompileShader_ =
        (PFNGLCOMPILESHADERPROC) wglGetProcAddress("glCompileShader");
    if (!Ep128EmuGLCompat::validProc(glCompileShader_))
      return false;
    glCreateProgram_ =
        (PFNGLCREATEPROGRAMPROC) wglGetProcAddress("glCreateProgram");
    if (!Ep128EmuGLCompat::validProc(glCreateProgram_))
      return false;
    glCreateShader_ =
        (PFNGLCREATESHADERPROC) wglGetProcAddress("glCreateShader");
    if (!Ep128EmuGLCompat::validProc(glCreateShader_))
      return false;
    glDeleteProgram_ =
        (PFNGLDELETEPROGRAMPROC) wglGetProcAddress("glDeleteProgram");
    if (!Ep128EmuGLCompat::validProc(glDeleteProgram_))
      return false;
    glDeleteShader_ =
        (PFNGLDELETESHADERPROC) wglGetProcAddress("glDeleteShader");
    if (!Ep128EmuGLCompat::validProc(glDeleteShader_))
      return false;
    glDetachShader_ =
        (PFNGLDETACHSHADERPROC) wglGetProcAddress("glDetachShader");
    if (!Ep128EmuGLCompat::validProc(glDetachShader_))
      return false;
    glGetShaderiv_ =
        (PFNGLGETSHADERIVPROC) wglGetProcAddress("glGetShaderiv");
    if (!Ep128EmuGLCompat::validProc(glGetShaderiv_))
      return false;
    glGetUniformLocation_ =
        (PFNGLGETUNIFORMLOCATIONPROC) wglGetProcAddress("glGetUniformLocation");
    if (!Ep128EmuGLCompat::validProc(glGetUniformLocation_))
      return false;
    glLinkProgram_ =
        (PFNGLLINKPROGRAMPROC) wglGetProcAddress("glLinkProgram");
    if (!Ep128EmuGLCompat::validProc(glLinkProgram_))
      return false;
    glShaderSource_ =
        (PFNGLSHADERSOURCEPROC) wglGetProcAddress("glShaderSource");
    if (!Ep128EmuGLCompat::validProc(glShaderSource_))
      return false;
    glUniform1f_ =
        (PFNGLUNIFORM1FPROC) wglGetProcAddress("glUniform1f");
    if (!Ep128EmuGLCompat::validProc(glUniform1f_))
      return false;
    glUniform1i_ =
        (PFNGLUNIFORM1IPROC) wglGetProcAddress("glUniform1i");
    if (!Ep128EmuGLCompat::validProc(glUniform1i_))
      return false;
    glUseProgram_ =
        (PFNGLUSEPROGRAMPROC) wglGetProcAddress("glUseProgram");
    if (!Ep128EmuGLCompat::validProc(glUseProgram_))
      return false;
    haveGLShaderFuncs = true;
  }
  return haveGLShaderFuncs;
}
#  endif
#endif

#ifdef ENABLE_GL_SHADERS

static const char *shaderSourceQ3[1] = {
  EP128EMU_SCANLINE_GLSL
  "uniform sampler2D textureHandle;\n"
  "uniform float lineShade;\n"
  "void main()\n"
  "{\n"
  "  float txc = gl_TexCoord[0][0];\n"
  "  float tyc = gl_TexCoord[0][1] + 0.015625;\n"
  "  vec4 p0  = texture2D(textureHandle, vec2(txc, tyc));\n"
  "  p0 = p0 * mix(epScanline(tyc * 100.531), 1.0, lineShade);\n"
  "  gl_FragColor = vec4(p0.r, p0.g, p0.b, 1.0);\n"
  "}\n"
};

static const char *shaderSourcePAL[1] = {
  EP128EMU_SCANLINE_GLSL
  "uniform sampler2D textureHandle;\n"
  "uniform float lineShade;\n"
  "const mat4 yuv2rgbMatrix = mat4( 1.21433,  0.00000,  0.38046, -1.95146,\n"
  "                                 1.21433, -0.09339, -0.19380,  0.59560,\n"
  "                                 1.21433,  0.48087,  0.00000, -2.33451,\n"
  "                                 0.00000,  0.00000,  0.00000,  0.00000);\n"
  "void main()\n"
  "{\n"
  "  float txc = gl_TexCoord[0][0];\n"
  "  float tyc = gl_TexCoord[0][1] + 0.015625;\n"
  "  vec4 pm5 = texture2D(textureHandle, vec2(txc - 0.00488, tyc));\n"
  "  vec4 pm4 = texture2D(textureHandle, vec2(txc - 0.00391, tyc));\n"
  "  vec4 pm3 = texture2D(textureHandle, vec2(txc - 0.00293, tyc));\n"
  "  vec4 pm2 = texture2D(textureHandle, vec2(txc - 0.00195, tyc));\n"
  "  vec4 pm1 = texture2D(textureHandle, vec2(txc - 0.00098, tyc));\n"
  "  vec4 p0  = texture2D(textureHandle, vec2(txc, tyc));\n"
  "  vec4 pp1 = texture2D(textureHandle, vec2(txc + 0.00098, tyc));\n"
  "  vec4 pp2 = texture2D(textureHandle, vec2(txc + 0.00195, tyc));\n"
  "  vec4 pp3 = texture2D(textureHandle, vec2(txc + 0.00293, tyc));\n"
  "  vec4 pp4 = texture2D(textureHandle, vec2(txc + 0.00391, tyc));\n"
  "  float ytmp = (pp3.g * 0.0196) + (pp2.g * -0.2353) + (pp1.g * 0.3529)\n"
  "               + p0.g + (pm1.g * 0.3333) + (pm2.g * 0.1373)\n"
  "               + (pm3.g * 0.0392);\n"
  "  vec2 ctmp = (pp4.br * 0.45) + (pp3.br * 0.68) + (pp2.br * 0.84)\n"
  "              + (pp1.br * 0.92) + p0.br + (pm1.br * 1.04)\n"
  "              + (pm2.br * 0.96) + (pm3.br * 0.80) + (pm4.br * 0.57)\n"
  "              + (pm5.br * 0.37);\n"
  "  float f = mix(epScanline(tyc * 100.531), 1.0, lineShade);\n"
  "  gl_FragColor = (vec4(ytmp, ctmp[0], ctmp[1], 1.0) * yuv2rgbMatrix) * f;\n"
  "}\n"
};

#endif  // ENABLE_GL_SHADERS

static void setTextureParameters(int displayQuality)
{
  glTexEnvi(GL_TEXTURE_ENV, GL_TEXTURE_ENV_MODE, GL_REPLACE);
  if (displayQuality > 0) {
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
  }
  else {
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
  }
  glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_REPEAT);
  glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_REPEAT);
  glPixelTransferf(GL_RED_SCALE, GLfloat(1));
  glPixelTransferf(GL_RED_BIAS, GLfloat(0));
  glPixelTransferf(GL_GREEN_SCALE, GLfloat(1));
  glPixelTransferf(GL_GREEN_BIAS, GLfloat(0));
  glPixelTransferf(GL_BLUE_SCALE, GLfloat(1));
  glPixelTransferf(GL_BLUE_BIAS, GLfloat(0));
  glPixelTransferf(GL_ALPHA_SCALE, GLfloat(1));
  glPixelTransferf(GL_ALPHA_BIAS, GLfloat(0));
}

static void initializeTexture(const Ep128Emu::VideoDisplay::DisplayParameters&
                                  dp,
                              const unsigned char *textureBuffer)
{
  GLsizei txtWidth = 1024;
  GLsizei txtHeight = 16;
  switch (dp.displayQuality) {
  case 0:
    txtHeight = 8;
    break;
  case 1:
    txtWidth = 512;
    break;
  }
  if (dp.displayQuality < 4) {
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGB, txtWidth, txtHeight, 0,
                 GL_RGB, GL_UNSIGNED_SHORT_5_6_5,
                 (const GLvoid *) textureBuffer);
  }
  else {
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGB, txtWidth, txtHeight, 0,
                 GL_RGBA, GL_UNSIGNED_INT_2_10_10_10_REV,
                 (const GLvoid *) textureBuffer);
  }
}

namespace Ep128Emu {

  bool OpenGLDisplay::compileShader(int shaderMode_)
  {
#ifdef ENABLE_GL_SHADERS
    if (shaderMode_ == shaderMode)
      return true;
    if (shaderMode != 0)
      deleteShader();
    if (shaderMode_ == 0)
      return true;
#  ifdef WIN32
    if (!queryGLShaderFunctions())
      return false;
#  endif
    shaderHandle = glCreateShader_(GL_FRAGMENT_SHADER);
    if (!shaderHandle)
      return false;
    programHandle = glCreateProgram_();
    if (!programHandle) {
      glDeleteShader_(GLuint(shaderHandle));
      shaderHandle = 0UL;
      return false;
    }
    glShaderSource_(GLuint(shaderHandle), GLsizei(1),
                    (shaderMode_ == 3 ? &(shaderSourceOmniScale[0]) :
                     (shaderMode_ == 2 ?
                      &(shaderSourcePAL[0]) : &(shaderSourceQ3[0]))),
                    (GLint *) 0);
    glAttachShader_(GLuint(programHandle), GLuint(shaderHandle));
    shaderMode = shaderMode_;
    glCompileShader_(GLuint(shaderHandle));
    GLint   compileStatus = GL_FALSE;
    glGetShaderiv_(GLuint(shaderHandle), GL_COMPILE_STATUS, &compileStatus);
    if (compileStatus == GL_FALSE && shaderMode_ != 3) {
      // Some old drivers accept the original shader but reject derivatives.
      const char *src = shaderMode_ == 2 ? shaderSourcePAL[0] : shaderSourceQ3[0];
      const char *legacy[2] = {
        "float epScanline(float phase) { return cos(phase) * -0.5 + 0.5; }\n",
        src + std::strlen(EP128EMU_SCANLINE_GLSL)
      };
      glShaderSource_(GLuint(shaderHandle), GLsizei(2), legacy, (GLint *) 0);
      glCompileShader_(GLuint(shaderHandle));
      glGetShaderiv_(GLuint(shaderHandle), GL_COMPILE_STATUS, &compileStatus);
    }
    if (compileStatus == GL_FALSE) {
      deleteShader();
      return false;
    }
    glLinkProgram_(GLuint(programHandle));
    return true;
#else
    (void) shaderMode_;
    shaderMode = 0;
    return false;
#endif  // ENABLE_GL_SHADERS
  }

  void OpenGLDisplay::deleteShader()
  {
#ifdef ENABLE_GL_SHADERS
    if (shaderMode == 0)
      return;
    disableShader();
#  ifdef WIN32
    if (!queryGLShaderFunctions())
      return;
#  endif
    shaderMode = 0;
    glDetachShader_(GLuint(programHandle), GLuint(shaderHandle));
    glDeleteProgram_(GLuint(programHandle));
    programHandle = 0UL;
    glDeleteShader_(GLuint(shaderHandle));
    shaderHandle = 0UL;
#endif  // ENABLE_GL_SHADERS
  }

  bool OpenGLDisplay::enableShader()
  {
#ifdef ENABLE_GL_SHADERS
    if (shaderMode == 0)
      return false;
#  ifdef WIN32
    if (!queryGLShaderFunctions())
      return false;
#  endif
    glUseProgram_(GLuint(programHandle));
    // FIXME: is it safe to use a constant texture ID of 0 here ?
    glUniform1i_(glGetUniformLocation_(GLuint(programHandle), "textureHandle"),
                 0);
    glUniform1f_(glGetUniformLocation_(GLuint(programHandle), "lineShade"),
                 displayParameters.lineShade * 0.998f + 0.001f);
    return true;
#else
    return false;
#endif  // ENABLE_GL_SHADERS
  }

  void OpenGLDisplay::disableShader()
  {
#ifdef ENABLE_GL_SHADERS
    if (shaderMode == 0)
      return;
#  ifdef WIN32
    if (!queryGLShaderFunctions())
      return;
#  endif
    glUseProgram_(GLuint(0));
#endif  // ENABLE_GL_SHADERS
  }

  // --------------------------------------------------------------------------

  OpenGLDisplay::Colormap::Colormap()
  {
    palette = new uint16_t[256];
    try {
      palette2 = new uint16_t[65536];
    }
    catch (...) {
      delete[] palette;
      throw;
    }
    DisplayParameters dp;
    setParams(dp);
  }

  OpenGLDisplay::Colormap::~Colormap()
  {
    delete[] palette;
    delete[] palette2;
  }

  void OpenGLDisplay::Colormap::setParams(const DisplayParameters& dp)
  {
    float   rTbl[256];
    float   gTbl[256];
    float   bTbl[256];
    for (size_t i = 0; i < 256; i++) {
      float   r = float(uint8_t(i)) / 255.0f;
      float   g = float(uint8_t(i)) / 255.0f;
      float   b = float(uint8_t(i)) / 255.0f;
      if (dp.indexToRGBFunc)
        dp.indexToRGBFunc(uint8_t(i), r, g, b);
      dp.applyColorCorrection(r, g, b);
      rTbl[i] = r;
      gTbl[i] = g;
      bTbl[i] = b;
    }
    for (size_t i = 0; i < 256; i++) {
      palette[i] = pixelConv(rTbl[i], gTbl[i], bTbl[i]);
    }
    double  lineShade_ = double(dp.lineShade * 0.5f);
    for (size_t i = 0; i < 256; i++) {
      for (size_t j = 0; j < 256; j++) {
        double  r = (rTbl[i] + rTbl[j]) * lineShade_;
        double  g = (gTbl[i] + gTbl[j]) * lineShade_;
        double  b = (bTbl[i] + bTbl[j]) * lineShade_;
        palette2[(i << 8) + j] = pixelConv(r, g, b);
      }
    }
  }

  uint16_t OpenGLDisplay::Colormap::pixelConv(double r, double g, double b)
  {
    int     ri = int(r >= 0.0 ? (r < 1.0 ? (r * 248.0 + 4.0) : 252.0) : 4.0);
    int     gi = int(g >= 0.0 ? (g < 1.0 ? (g * 504.0 + 4.0) : 508.0) : 4.0);
    int     bi = int(b >= 0.0 ? (b < 1.0 ? (b * 248.0 + 4.0) : 252.0) : 4.0);
    if (((ri | bi) & 7) < 2 && (gi & 7) >= 6)
      gi = gi + 4;
    if (((ri & bi) & 7) >= 6 && (gi & 7) < 2)
      gi = gi - 4;
    return uint16_t(((ri & 0x00F8) << 8) | ((gi & 0x01F8) << 2) | (bi >> 3));
  }

  // --------------------------------------------------------------------------

  OpenGLDisplay::Colormap_YUV::Colormap_YUV()
  {
    palette0 = new uint32_t[512];
    palette1 = &(palette0[256]);
    DisplayParameters dp;
    setParams(dp);
  }

  OpenGLDisplay::Colormap_YUV::~Colormap_YUV()
  {
    delete[] palette0;
  }

  void OpenGLDisplay::Colormap_YUV::setParams(const DisplayParameters& dp)
  {
    DisplayParameters dp_(dp);
    for (size_t i = 0; i < 256; i++) {
      float   r0 = float(uint8_t(i)) / 255.0f;
      float   g0 = r0;
      float   b0 = r0;
      if (dp_.indexToRGBFunc)
        dp_.indexToRGBFunc(uint8_t(i), r0, g0, b0);
      float   r1 = r0;
      float   g1 = g0;
      float   b1 = b0;
      dp_.hueShift = dp.hueShift + 15.0f;
      dp_.applyColorCorrection(r0, g0, b0);
      palette0[i] = pixelConv(r0, g0, b0);
      dp_.hueShift = dp.hueShift - 15.0f;
      dp_.applyColorCorrection(r1, g1, b1);
      palette1[i] = pixelConv(r1, g1, b1);
    }
  }

  uint32_t OpenGLDisplay::Colormap_YUV::pixelConv(double r, double g, double b)
  {
    double  y = (r * 0.299) + (g * 0.587) + (b * 0.114);
    double  u = (b - y) * (1.0 / 0.886);
    double  v = (r - y) * (1.0 / 0.701);
    y = (y > -0.5 ? (y < 1.5 ? y : 1.5) : -0.5);
    u = (u > -2.0 ? (u < 2.0 ? u : 2.0) : -2.0);
    v = (v > -2.0 ? (v < 2.0 ? v : 2.0) : -2.0);
    return uint32_t(int32_t(v * 255.75 + 512.0)
                    + (int32_t(y * 511.5 + 256.25) << 10)
                    + (int32_t(u * 255.75 + 512.0) << 20));
  }

  // --------------------------------------------------------------------------

  OpenGLDisplay::OpenGLDisplay(int xx, int yy, int ww, int hh,
                               const char *lbl, bool isDoubleBuffered)
    : Fl_Gl_Window(xx, yy, ww, hh, lbl),
      FLTKDisplay_(),
#if defined(WIN32) && defined(EP128EMU_WINPACING)
      nextPresentationTime(0.0),
      presentationInterval(1.0 / 60.0),
      presentationVSync(false),
      swapControlContext((void *) 0),
      swapControlWindow((void *) 0),
      swapControlMonitor((void *) 0),
      swapControlMode(-1),
      savedSwapInterval(1),
      swapIntervalChanged(false),
#endif
      colormap(),
      linesChanged((bool *) 0),
      textureBuffer16((uint16_t *) 0),
      scale2xTextureID(0UL),
      textureID(0UL),
      forceUpdateLineCnt(0),
      forceUpdateLineMask(0),
      redrawFlag(false),
      hostPresentationPaused(false),
      prvFrameWasOdd(false),
      lastLineNum(-2),
      displayFrameRate(60.0),
      inputFrameRate(50.0),
      rewindRingResetPending(false),
      rewindGLClearPending(false),
      ringBufferReadPos(0.0),
      ringBufferWritePos(2),
      shaderMode(0),
      shaderHandle(0UL),
      programHandle(0UL),
      textureSpace((unsigned char *) 0),
      textureBuffer32((uint32_t *) 0),
      colormap32()
  {
    try {
      for (size_t n = 0; n < 4; n++)
        frameRingBuffer[n] = (Message_LineData **) 0;
      linesChanged = new bool[289];
      for (size_t n = 0; n < 289; n++)
        linesChanged[n] = false;
      textureBuffer32 = new uint32_t[1024 * 16];  // max texture size = 1024x16
      textureSpace = reinterpret_cast< unsigned char * >(textureBuffer32);
      textureBuffer16 = reinterpret_cast< uint16_t * >(textureSpace);
      std::memset(textureSpace, 0, sizeof(uint32_t) * 1024 * 16);
      for (size_t n = 0; n < 4; n++) {
        frameRingBuffer[n] = new Message_LineData*[578];
        for (size_t yc = 0; yc < 578; yc++)
          frameRingBuffer[n][yc] = (Message_LineData *) 0;
      }
    }
    catch (...) {
      if (linesChanged)
        delete[] linesChanged;
      if (textureBuffer32)
        delete[] textureBuffer32;
      for (size_t n = 0; n < 4; n++) {
        if (frameRingBuffer[n])
          delete[] frameRingBuffer[n];
      }
      throw;
    }
    displayParameters.bufferingMode = (isDoubleBuffered ? 1 : 0);
    savedDisplayParameters.bufferingMode = (isDoubleBuffered ? 1 : 0);
    this->mode(FL_RGB | (isDoubleBuffered ? FL_DOUBLE : FL_SINGLE));
  }

  OpenGLDisplay::~OpenGLDisplay()
  {
    Fl::remove_idle(&fltkIdleCallback, (void *) this);
    deleteShader();
    if (scale2xTextureID) {
      GLuint id = GLuint(scale2xTextureID);
      scale2xTextureID = 0UL;
      glDeleteTextures(1, &id);
    }
    if (textureID) {
      GLuint  tmp = GLuint(textureID);
      textureID = 0UL;
      glDeleteTextures(1, &tmp);
    }
    delete[] textureBuffer32;
    delete[] linesChanged;
    for (size_t n = 0; n < 4; n++) {
      for (size_t yc = 0; yc < 578; yc++) {
        Message *m = frameRingBuffer[n][yc];
        if (m) {
          frameRingBuffer[n][yc] = (Message_LineData *) 0;
          std::free(m);
        }
      }
      delete[] frameRingBuffer[n];
    }
  }

  void OpenGLDisplay::drawFrame_quality0(Message_LineData **lineBuffers_,
                                         double x0, double y0,
                                         double x1, double y1, bool oddFrame_)
  {
    unsigned char lineBuf1[768];
    unsigned char *curLine_ = &(lineBuf1[0]);
    // full horizontal resolution, no interlace (768x288)
    // no texture filtering or effects
    for (size_t yc = 0; yc < 288; yc += 8) {
      for (size_t offs = 0; offs < 8; offs++) {
        // decode video data
        const unsigned char *bufp = (unsigned char *) 0;
        size_t  nBytes = 0;
        size_t  lineNum = ((yc + offs + 1) << 1) + size_t(oddFrame_);
        if (lineBuffers_[lineNum]) {
          lineBuffers_[lineNum]->getLineData(bufp, nBytes);
          decodeLine(curLine_, bufp, nBytes);
        }
        else {
          std::memset(curLine_, 0, 768);
        }
        // build 16-bit texture:
        // full horizontal resolution, no interlace (768x8)
        uint16_t  *txtp = &(textureBuffer16[offs * 768]);
        for (size_t xc = 0; xc < 768; xc++)
          txtp[xc] = colormap(curLine_[xc]);
      }
      // load texture
      glTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, 768, 8,
                      GL_RGB, GL_UNSIGNED_SHORT_5_6_5,
                      (GLvoid *) textureBuffer16);
      // update display
      double  ycf0 = y0 + ((double(int(yc << 1)) * (1.0 / 576.0))
                           * (y1 - y0));
      double  ycf1 = y0 + ((double(int(yc << 1) + 16) * (1.0 / 576.0))
                           * (y1 - y0));
      glBegin(GL_QUADS);
      glTexCoord2f(GLfloat(0.0), GLfloat(0.001 / 8.0));
      glVertex2f(GLfloat(x0), GLfloat(ycf0));
      glTexCoord2f(GLfloat(768.0 / 1024.0), GLfloat(0.001 / 8.0));
      glVertex2f(GLfloat(x1), GLfloat(ycf0));
      glTexCoord2f(GLfloat(768.0 / 1024.0), GLfloat(7.999 / 8.0));
      glVertex2f(GLfloat(x1), GLfloat(ycf1));
      glTexCoord2f(GLfloat(0.0), GLfloat(7.999 / 8.0));
      glVertex2f(GLfloat(x0), GLfloat(ycf1));
      glEnd();
    }
  }

  void OpenGLDisplay::drawFrame_quality1(Message_LineData **lineBuffers_,
                                         double x0, double y0,
                                         double x1, double y1, bool oddFrame_)
  {
    unsigned char lineBuf1[768];
    GLfloat txtycf0 = GLfloat(1.0 / 16.0);
    GLfloat txtycf1 = GLfloat(15.0 / 16.0);
    if (oddFrame_) {
      // interlace
      txtycf0 -= GLfloat(0.5 / 16.0);
      txtycf1 -= GLfloat(0.5 / 16.0);
    }
    unsigned char *curLine_ = &(lineBuf1[0]);
    // half horizontal resolution, no interlace (384x288)
    for (size_t yc = 0; yc < 588; yc += 28) {
      for (size_t offs = size_t(oddFrame_); offs < 32; offs += 2) {
        // decode video data
        const unsigned char *bufp = (unsigned char *) 0;
        size_t  nBytes = 0;
        if ((yc + offs) < 578) {
          if (lineBuffers_[yc + offs])
            lineBuffers_[yc + offs]->getLineData(bufp, nBytes);
        }
        if (bufp)
          decodeLine(curLine_, bufp, nBytes);
        else
          std::memset(curLine_, 0, 768);
        // build 16-bit texture
        uint16_t  *txtp = &(textureBuffer16[(offs >> 1) * 384]);
        for (size_t xc = 0; xc < 768; xc += 2)
          txtp[xc >> 1] = colormap(curLine_[xc], curLine_[xc + 1]);
      }
      // load texture
      glTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, 384, 16,
                      GL_RGB, GL_UNSIGNED_SHORT_5_6_5,
                      (GLvoid *) textureBuffer16);
      // update display
      double  ycf0 = y0 + ((double(int(yc)) * (1.0 / 576.0)) * (y1 - y0));
      double  ycf1 = y0 + ((double(int(yc + 28)) * (1.0 / 576.0)) * (y1 - y0));
      if (yc == 560) {
        ycf1 -= ((y1 - y0) * (12.0 / 576.0));
        txtycf1 -= GLfloat(6.0 / 16.0);
      }
      glBegin(GL_QUADS);
      glTexCoord2f(GLfloat(0.0), txtycf0);
      glVertex2f(GLfloat(x0), GLfloat(ycf0));
      glTexCoord2f(GLfloat(384.0 / 512.0), txtycf0);
      glVertex2f(GLfloat(x1), GLfloat(ycf0));
      glTexCoord2f(GLfloat(384.0 / 512.0), txtycf1);
      glVertex2f(GLfloat(x1), GLfloat(ycf1));
      glTexCoord2f(GLfloat(0.0), txtycf1);
      glVertex2f(GLfloat(x0), GLfloat(ycf1));
      glEnd();
    }
  }

  void OpenGLDisplay::drawFrame_quality2(Message_LineData **lineBuffers_,
                                         double x0, double y0,
                                         double x1, double y1, bool oddFrame_)
  {
    unsigned char lineBuf1[768];
    GLfloat txtycf0 = GLfloat(1.0 / 16.0);
    GLfloat txtycf1 = GLfloat(15.0 / 16.0);
    if (oddFrame_) {
      // interlace
      txtycf0 -= GLfloat(0.5 / 16.0);
      txtycf1 -= GLfloat(0.5 / 16.0);
    }
    unsigned char *curLine_ = &(lineBuf1[0]);
    // full horizontal resolution, no interlace (768x288)
    for (size_t yc = 0; yc < 588; yc += 28) {
      for (size_t offs = size_t(oddFrame_); offs < 32; offs += 2) {
        // decode video data
        const unsigned char *bufp = (unsigned char *) 0;
        size_t  nBytes = 0;
        if ((yc + offs) < 578) {
          if (lineBuffers_[yc + offs])
            lineBuffers_[yc + offs]->getLineData(bufp, nBytes);
        }
        if (bufp)
          decodeLine(curLine_, bufp, nBytes);
        else
          std::memset(curLine_, 0, 768);
        // build 16-bit texture
        uint16_t  *txtp = &(textureBuffer16[(offs >> 1) * 768]);
        for (size_t xc = 0; xc < 768; xc++)
          txtp[xc] = colormap(curLine_[xc]);
      }
      // load texture
      glTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, 768, 16,
                      GL_RGB, GL_UNSIGNED_SHORT_5_6_5,
                      (GLvoid *) textureBuffer16);
      // update display
      double  ycf0 = y0 + ((double(int(yc)) * (1.0 / 576.0)) * (y1 - y0));
      double  ycf1 = y0 + ((double(int(yc + 28)) * (1.0 / 576.0)) * (y1 - y0));
      if (yc == 560) {
        ycf1 -= ((y1 - y0) * (12.0 / 576.0));
        txtycf1 -= GLfloat(6.0 / 16.0);
      }
      glBegin(GL_QUADS);
      glTexCoord2f(GLfloat(0.0), txtycf0);
      glVertex2f(GLfloat(x0), GLfloat(ycf0));
      glTexCoord2f(GLfloat(768.0 / 1024.0), txtycf0);
      glVertex2f(GLfloat(x1), GLfloat(ycf0));
      glTexCoord2f(GLfloat(768.0 / 1024.0), txtycf1);
      glVertex2f(GLfloat(x1), GLfloat(ycf1));
      glTexCoord2f(GLfloat(0.0), txtycf1);
      glVertex2f(GLfloat(x0), GLfloat(ycf1));
      glEnd();
    }
  }

  void OpenGLDisplay::drawFrame_quality3(Message_LineData **lineBuffers_,
                                         double x0, double y0,
                                         double x1, double y1, bool oddFrame_)
  {
    if (shaderMode != 1) {
      if (!compileShader(1)) {
        displayParameters.displayQuality = 2;
        drawFrame_quality2(lineBuffers_, x0, y0, x1, y1, oddFrame_);
        return;
      }
    }
    if (!enableShader()) {
      deleteShader();
      displayParameters.displayQuality = 2;
      drawFrame_quality2(lineBuffers_, x0, y0, x1, y1, oddFrame_);
      return;
    }
    unsigned char lineBuf1[768];
    GLfloat txtycf0 = GLfloat(1.0 / 16.0);
    GLfloat txtycf1 = GLfloat(15.0 / 16.0);
    if (oddFrame_) {
      // interlace
      txtycf0 -= GLfloat(0.5 / 16.0);
      txtycf1 -= GLfloat(0.5 / 16.0);
    }
    unsigned char *curLine_ = &(lineBuf1[0]);
    // full horizontal resolution, interlace with shader (768x288)
    for (size_t yc = 0; yc < 588; yc += 28) {
      for (size_t offs = size_t(oddFrame_); offs < 32; offs += 2) {
        // decode video data
        const unsigned char *bufp = (unsigned char *) 0;
        size_t  nBytes = 0;
        if ((yc + offs) < 578) {
          if (lineBuffers_[yc + offs])
            lineBuffers_[yc + offs]->getLineData(bufp, nBytes);
        }
        if (bufp)
          decodeLine(curLine_, bufp, nBytes);
        else
          std::memset(curLine_, 0, 768);
        // build 16-bit texture
        uint16_t  *txtp = &(textureBuffer16[(offs >> 1) * 768]);
        for (size_t xc = 0; xc < 768; xc++)
          txtp[xc] = colormap(curLine_[xc]);
      }
      // load texture
      glTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, 768, 16,
                      GL_RGB, GL_UNSIGNED_SHORT_5_6_5,
                      (GLvoid *) textureBuffer16);
      // update display
      double  ycf0 = y0 + ((double(int(yc)) * (1.0 / 576.0)) * (y1 - y0));
      double  ycf1 = y0 + ((double(int(yc + 28)) * (1.0 / 576.0)) * (y1 - y0));
      if (yc == 560) {
        ycf1 -= ((y1 - y0) * (12.0 / 576.0));
        txtycf1 -= GLfloat(6.0 / 16.0);
      }
      glBegin(GL_QUADS);
      glTexCoord2f(GLfloat(0.0), txtycf0);
      glVertex2f(GLfloat(x0), GLfloat(ycf0));
      glTexCoord2f(GLfloat(768.0 / 1024.0), txtycf0);
      glVertex2f(GLfloat(x1), GLfloat(ycf0));
      glTexCoord2f(GLfloat(768.0 / 1024.0), txtycf1);
      glVertex2f(GLfloat(x1), GLfloat(ycf1));
      glTexCoord2f(GLfloat(0.0), txtycf1);
      glVertex2f(GLfloat(x0), GLfloat(ycf1));
      glEnd();
    }
    disableShader();
  }

  void OpenGLDisplay::drawFrame_quality4(Message_LineData **lineBuffers_,
                                         double x0, double y0,
                                         double x1, double y1, bool oddFrame_)
  {
    if (shaderMode != 2) {
      if (!compileShader(2)) {
        displayParameters.displayQuality = 2;
        drawFrame_quality2(lineBuffers_, x0, y0, x1, y1, oddFrame_);
        return;
      }
    }
    if (!enableShader()) {
      deleteShader();
      displayParameters.displayQuality = 2;
      drawFrame_quality2(lineBuffers_, x0, y0, x1, y1, oddFrame_);
      return;
    }
    double  yOffs = (y1 - y0) * (-2.0 / 576.0);
    unsigned char lineBuf1[768];
    unsigned char *curLine_ = &(lineBuf1[0]);
    uint32_t  prvTextureLine[768];
    for (int xc = 0; xc < 768; xc++)
      prvTextureLine[xc] = 0x20000200U;
    // full horizontal resolution, interlace (768x576), TV emulation
    for (int yc = int(oddFrame_) - 4; yc < 594; yc += 26) {
      if (yc > 0) {
        std::memcpy(&(textureBuffer32[0]), &(textureBuffer32[13 * 768]),
                    sizeof(uint32_t) * size_t(3 * 768));
      }
      for (int offs = (yc > 0 ? 6 : 0); offs < 32; offs += 2) {
        // decode video data
        const unsigned char *bufp = (unsigned char *) 0;
        size_t  nBytes = 0;
        if ((unsigned int) (yc + offs) < 578U) {
          if (lineBuffers_[yc + offs])
            lineBuffers_[yc + offs]->getLineData(bufp, nBytes);
        }
        if (bufp)
          decodeLine(curLine_, bufp, nBytes);
        else
          std::memset(curLine_, 0, 768);
        // build 32-bit texture
        uint32_t  *txtp = &(textureBuffer32[(offs >> 1) * 768]);
        const uint32_t  yMask = 0x000FFC00U;
        const uint32_t  cMask = 0x3FF003FFU;
        if ((yc + offs) & 2) {
          for (size_t xc = 0; xc < 768; xc += 2) {
            uint32_t  p = colormap32.getColor_1(curLine_[xc]);
            uint32_t  c = p & cMask;
            txtp[xc] = (p & yMask) | (((prvTextureLine[xc] + c) >> 1) & cMask);
            prvTextureLine[xc] = c;
            p = colormap32.getColor_1(curLine_[xc + 1]);
            c = p & cMask;
            txtp[xc + 1] =
                (p & yMask) | (((prvTextureLine[xc + 1] + c) >> 1) & cMask);
            prvTextureLine[xc + 1] = c;
          }
        }
        else {
          for (size_t xc = 0; xc < 768; xc += 2) {
            uint32_t  p = colormap32.getColor_0(curLine_[xc]);
            uint32_t  c = p & cMask;
            txtp[xc] = (p & yMask) | (((prvTextureLine[xc] + c) >> 1) & cMask);
            prvTextureLine[xc] = c;
            p = colormap32.getColor_0(curLine_[xc + 1]);
            c = p & cMask;
            txtp[xc + 1] =
                (p & yMask) | (((prvTextureLine[xc + 1] + c) >> 1) & cMask);
            prvTextureLine[xc + 1] = c;
          }
        }
      }
      // load texture
      glTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, 768, 16,
                      GL_RGBA, GL_UNSIGNED_INT_2_10_10_10_REV,
                      (GLvoid *) textureBuffer32);
      // update display
      double  ycf0 =
          y0 + ((double(yc + 4) * (1.0 / 576.0)) * (y1 - y0)) + yOffs;
      double  ycf1 =
          y0 + ((double(yc + 30) * (1.0 / 576.0)) * (y1 - y0)) + yOffs;
      double  txtycf0 = 2.0 / 16.0;
      double  txtycf1 = 15.0 / 16.0;
      if (ycf0 < y0) {
        txtycf0 -= ((ycf0 - y0) * (288.0 / 16.0) / (y1 - y0));
        ycf0 = y0;
      }
      if (yc >= 568) {
        ycf1 -= ((y1 - y0) * (20.0 / 576.0));
        txtycf1 -= (10.0 / 16.0);
      }
      glBegin(GL_QUADS);
      glTexCoord2f(GLfloat(0.0), GLfloat(txtycf0));
      glVertex2f(GLfloat(x0), GLfloat(ycf0));
      glTexCoord2f(GLfloat(768.0 / 1024.0), GLfloat(txtycf0));
      glVertex2f(GLfloat(x1), GLfloat(ycf0));
      glTexCoord2f(GLfloat(768.0 / 1024.0), GLfloat(txtycf1));
      glVertex2f(GLfloat(x1), GLfloat(ycf1));
      glTexCoord2f(GLfloat(0.0), GLfloat(txtycf1));
      glVertex2f(GLfloat(x0), GLfloat(ycf1));
      glEnd();
    }
    disableShader();
  }

#if defined(WIN32) && defined(EP128EMU_WINPACING)
  void OpenGLDisplay::updatePresentationSync()
  {
    // Swap control is window state; resolve entry points in the current context.
    HDC dc = wglGetCurrentDC();
    HGLRC rc = wglGetCurrentContext();
    HWND window = dc ? WindowFromDC(dc) : (HWND) 0;
    HMONITOR monitor = window ? MonitorFromWindow(window,
                                        MONITOR_DEFAULTTONEAREST) : (HMONITOR) 0;
    int requestedMode = videoResampleEnabled ? 1 : 0;
    if (valid() && swapControlContext == (void *) rc &&
        swapControlWindow == (void *) window &&
        swapControlMonitor == (void *) monitor &&
        swapControlMode == requestedMode &&
        GetTickCount() - lastDisplayQuery < 2000UL)
      return;
    lastDisplayQuery = GetTickCount();
    if (!dc || !rc || !window) {
      presentationVSync = false;
      return;
    }
    const bool identityChanged = swapControlContext != (void *) rc ||
        swapControlWindow != (void *) window || swapControlMonitor != (void *) monitor ||
        swapControlMode != requestedMode;
    const bool oldVSync = presentationVSync;
    const double oldInterval = presentationInterval;
    if (swapControlWindow != (void *) window) {
      // A recreated window has its own original swap interval.
      swapIntervalChanged = false;
      savedSwapInterval = 1;
    }
    swapControlContext = (void *) rc;
    swapControlWindow = (void *) window;
    swapControlMonitor = (void *) monitor;
    swapControlMode = requestedMode;
    presentationVSync = false;
    if (identityChanged) nextPresentationTime = 0.0;
    presentationInterval = 1.0 / 60.0;
    MONITORINFOEXA info;
    std::memset(&info, 0, sizeof(info));
    info.cbSize = sizeof(info);
    DEVMODEA mode;
    std::memset(&mode, 0, sizeof(mode));
    mode.dmSize = sizeof(mode);
    if (monitor && GetMonitorInfoA(monitor, (MONITORINFO *) &info) &&
        EnumDisplaySettingsExA(info.szDevice, ENUM_CURRENT_SETTINGS, &mode, 0) &&
        mode.dmDisplayFrequency >= 20 && mode.dmDisplayFrequency <= 500)
      presentationInterval = 1.0 / double(mode.dmDisplayFrequency);
    if (oldInterval != presentationInterval) nextPresentationTime = 0.0;
    typedef const char *(WINAPI *GetExtensionsARB)(HDC);
    typedef const char *(WINAPI *GetExtensionsEXT)();
    typedef BOOL (WINAPI *SetInterval)(int);
    typedef int (WINAPI *GetInterval)();
    // Some WGL implementations use 1, 2, 3 or -1 as failure sentinels.
    const auto lookup = [](const char *name) -> PROC {
      PROC p = wglGetProcAddress(name);
      return Ep128EmuGLCompat::validProc(p) ? p : (PROC) 0;
    };
    GetExtensionsARB getARB = (GetExtensionsARB)
        lookup("wglGetExtensionsStringARB");
    GetExtensionsEXT getEXT = (GetExtensionsEXT)
        lookup("wglGetExtensionsStringEXT");
    const char *extensions = getARB ? getARB(dc) : (const char *) 0;
    if (!extensions && getEXT)
      extensions = getEXT();
    if (!Ep128EmuGLCompat::hasExtension(extensions, "WGL_EXT_swap_control"))
      return;
    SetInterval setInterval = (SetInterval) lookup("wglSwapIntervalEXT");
    GetInterval getInterval = (GetInterval) lookup("wglGetSwapIntervalEXT");
    if (!setInterval || !getInterval)
      return;
    if (videoResampleEnabled) {
      if (!swapIntervalChanged)
        savedSwapInterval = getInterval();
      if (getInterval() == 1 || setInterval(1)) {
        swapIntervalChanged = (savedSwapInterval != 1);
        presentationVSync = (getInterval() == 1);
      }
    }
    else if (swapIntervalChanged) {
      if (getInterval() == savedSwapInterval ||
          (setInterval(savedSwapInterval) && getInterval() == savedSwapInterval))
        swapIntervalChanged = false;
    }
    if (oldVSync != presentationVSync) nextPresentationTime = 0.0;
  }

#endif

  void OpenGLDisplay::fltkIdleCallback(void *userData_)
  {
#if defined(WIN32) && defined(EP128EMU_WINPACING)
    if (winPacingEnabled()) {
      OpenGLDisplay *d = static_cast<OpenGLDisplay *>(userData_);
      double wait = d->presentationVSync ? 0.001 :
          d->nextPresentationTime - d->presentationTimer.getRealTime();
      // Never block the FLTK event loop for a full refresh period.
      if (d->hostPresentationPaused || wait <= 0.0) wait = 0.001;
      if (wait > 0.002) wait = 0.002;
      Fl::unlock();
      Timer::wait(wait);
      Fl::lock();
      return;
    }
#endif
    (void) userData_;
    Fl::unlock();
    Timer::wait(0.000001);
    Fl::lock();
  }

  void OpenGLDisplay::setPresentationPaused(bool paused)
  {
    // Only the FLTK GUI thread calls this method. CPU pause is handled by
    // VMThread separately; keep existing ring buffers for live resampling
    // and let paused Next/Previous render straight from lineBuffers.
    if (hostPresentationPaused == paused)
      return;
    if (!paused && videoResampleEnabled) {
      // Seed the next interpolated frame from the *current*, possibly
      // frame-stepped paused image rather than the stale pre-pause ring.
      copyFrameToRingBuffer();
      ringBufferReadPos = double((ringBufferWritePos + 3) & 3);
    }
    hostPresentationPaused = paused;
    // A resampling idle callback forces Fl::wait() to poll even when the
    // guest is stopped. Keep normal check/awake/timeout handlers alive.
    if (paused)
      Fl::remove_idle(&fltkIdleCallback, (void *) this);
    else if (videoResampleEnabled &&
             !Fl::has_idle(&fltkIdleCallback, (void *) this))
      Fl::add_idle(&fltkIdleCallback, (void *) this);
#if defined(WIN32) && defined(EP128EMU_WINPACING)
    presentationTimer.reset();
    nextPresentationTime = 0.0;
#endif
    displayFrameRateTimer.reset();
    inputFrameRateTimer.reset();
    redrawFlag = true;
  }

  bool OpenGLDisplay::drawFrame_pixelArt(
      Message_LineData **frame, double x0, double y0, double x1, double y1)
  {
    // A separate persistent host-side texture; never touch the NICK/TVC
    // scanline buffers, guest VRAM, recording or rewind frame ownership.
    GLint maxTexture = 0;
    glGetIntegerv(GL_MAX_TEXTURE_SIZE, &maxTexture);
    if (!frame || maxTexture < 2048)
      return false;
    // Evaluate only visible Scale2x/4x samples on each native row grid.
    GLint vp[4] = {0, 0, 0, 0};
    glGetIntegerv(GL_VIEWPORT, vp);
    int viewWidth = int(double(vp[2]) * (x1 - x0) + 0.5);
    int viewHeight = int(double(vp[3]) * (y1 - y0) + 0.5);
    if (viewWidth < 1 || viewHeight < 1)
      return false;
    // A 2048 texture is enough on the original GL hardware contract.
    // On ultra-high-resolution viewports, nearest-neighbor upscaling
    // from the 2048-wide sampled raster preserves edge colors.
    const bool isOmniScale = (displayParameters.pixelArtScale == 8);
    if (!isOmniScale) {
      if (viewWidth > 2048) viewWidth = 2048;
      if (viewHeight > 2048) viewHeight = 2048;
    }
    const bool isScale4x = (displayParameters.pixelArtScale == 4);
    PixelArt::NativeGrid grid;
    grid.frame(frame);
    try {
      scale2xInput.resize(768U * 576U);
      if (isScale4x) scale2xOutput.resize(1536U * 1152U);
      if (!isOmniScale)
        pixelArtViewport.resize(size_t(viewWidth) * size_t(viewHeight));
      unsigned char indices[768];
      for (unsigned sy = 0; sy < grid.height; sy++) {
        const unsigned lineNum = grid.lineNumber(sy);
        const unsigned char *data = 0; size_t bytes = 0;
        if (frame[lineNum]) frame[lineNum]->getLineData(data, bytes);
        if (data) decodeLine(indices, data, bytes);
        else std::memset(indices, 0, sizeof(indices));
        uint16_t *lineOut = &scale2xInput[size_t(sy) * 768];
        const unsigned pitch = grid.pitch[sy];
        for (unsigned sx = 0; sx < 768U / pitch; sx++)
          lineOut[sx] = colormap(indices[sx * pitch]);
      }
      if (!isOmniScale && !PixelArt::nativeViewport(
              scale2xInput.data(), grid,
              isScale4x ? scale2xOutput.data() : (uint16_t *) 0,
              pixelArtViewport.data(), size_t(viewWidth), size_t(viewHeight), isScale4x, colormap(uint8_t(0))))
        return false;
    }
    catch (...) { return false; }

#ifdef ENABLE_GL_SHADERS
    if (isOmniScale && !compileShader(3)) return false;
#else
    if (isOmniScale) return false;
#endif
    const GLint uploadWidth = (isOmniScale ? 768 : viewWidth);
    const GLint uploadHeight = (isOmniScale ? int(grid.height) : viewHeight);
    const void *uploadPixels = (isOmniScale
                                  ? static_cast<const void *>(scale2xInput.data())
                                  : static_cast<const void *>(pixelArtViewport.data()));
    GLint savedBinding = 0;
    GLint oldUnpack = 4;
    glGetIntegerv(GL_TEXTURE_BINDING_2D, &savedBinding);
    glGetIntegerv(GL_UNPACK_ALIGNMENT, &oldUnpack);
    glEnable(GL_TEXTURE_2D);
    if (!scale2xTextureID) {
      GLuint id = 0;
      glGenTextures(1, &id);
      scale2xTextureID = (unsigned long) id;
      if (!id) return false;
      glBindTexture(GL_TEXTURE_2D, id);
      glTexImage2D(GL_TEXTURE_2D, 0, GL_RGB, 2048, 2048, 0,
                   GL_RGB, GL_UNSIGNED_SHORT_5_6_5, (const GLvoid *) 0);
    }
    glBindTexture(GL_TEXTURE_2D, GLuint(scale2xTextureID));
    glTexEnvi(GL_TEXTURE_ENV, GL_TEXTURE_ENV_MODE, GL_REPLACE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    glPixelStorei(GL_UNPACK_ALIGNMENT, 2);
    glTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, uploadWidth, uploadHeight,
                    GL_RGB, GL_UNSIGNED_SHORT_5_6_5, uploadPixels);
    glPixelStorei(GL_UNPACK_ALIGNMENT, oldUnpack);
    glDisable(GL_BLEND);
    glColor4f(GLfloat(1), GLfloat(1), GLfloat(1), GLfloat(1));
#ifdef ENABLE_GL_SHADERS
    if (isOmniScale) {
      if (!enableShader()) {
        glBindTexture(GL_TEXTURE_2D, GLuint(savedBinding));
        return false;
      }
      glUniform1f_(glGetUniformLocation_(GLuint(programHandle), "outputWidth"),
                   GLfloat(viewWidth));
      glUniform1f_(glGetUniformLocation_(GLuint(programHandle), "outputHeight"),
                   GLfloat(viewHeight));
      const uint16_t blank = colormap(uint8_t(0));
      glUniform1f_(glGetUniformLocation_(GLuint(programHandle), "blankRed"), GLfloat((blank >> 11) & 31) / 31.0f);
      glUniform1f_(glGetUniformLocation_(GLuint(programHandle), "blankGreen"), GLfloat((blank >> 5) & 63) / 63.0f);
      glUniform1f_(glGetUniformLocation_(GLuint(programHandle), "blankBlue"), GLfloat(blank & 31) / 31.0f);
    }
#endif
    for (unsigned top = 0; top < (isOmniScale ? grid.height : 1U);) {
      const unsigned end = isOmniScale ? grid.last[top] : 1U;
      const unsigned nativeWidth = isOmniScale ? 768U / grid.pitch[top] : unsigned(uploadWidth);
      const double sourceHeight = isOmniScale ? double(grid.height) : 1.0;
#ifdef ENABLE_GL_SHADERS
      if (isOmniScale) {
        glUniform1f_(glGetUniformLocation_(GLuint(programHandle), "inputWidth"), GLfloat(nativeWidth));
        glUniform1f_(glGetUniformLocation_(GLuint(programHandle), "inputHeight"), GLfloat(grid.height));
        glUniform1f_(glGetUniformLocation_(GLuint(programHandle), "firstRow"), GLfloat(top));
        glUniform1f_(glGetUniformLocation_(GLuint(programHandle), "lastRow"), GLfloat(end - 1));
        glUniform1f_(glGetUniformLocation_(GLuint(programHandle), "sourcePixelPitch"), 1.0f);
        glUniform1f_(glGetUniformLocation_(GLuint(programHandle), "textureWidth"), 2048.0f);
        glUniform1f_(glGetUniformLocation_(GLuint(programHandle), "textureHeight"), 2048.0f);
      }
#endif
      const GLfloat u = GLfloat(double(nativeWidth) / 2048.0);
      // A single odd field starts half a native row below the even field.
      const double offset = isOmniScale && grid.height == 288 ? grid.field * 0.5 : 0.0;
      const double sourceTop = top == 0 ? -offset : double(top);
      const double sourceEnd = std::min(double(end), sourceHeight - offset);
      const GLfloat v0 = isOmniScale ? GLfloat(sourceTop / 2048.0) : 0.0f;
      const GLfloat v1 = isOmniScale ? GLfloat(sourceEnd / 2048.0) : GLfloat(double(uploadHeight) / 2048.0);
      const GLfloat by0 = GLfloat(y0 + (y1 - y0) * (sourceTop + offset) / sourceHeight);
      const GLfloat by1 = GLfloat(y0 + (y1 - y0) * (sourceEnd + offset) / sourceHeight);
      glBegin(GL_QUADS);
      glTexCoord2f(0.0f, v0); glVertex2f(GLfloat(x0), by0);
      glTexCoord2f(u, v0); glVertex2f(GLfloat(x1), by0);
      glTexCoord2f(u, v1); glVertex2f(GLfloat(x1), by1);
      glTexCoord2f(0.0f, v1); glVertex2f(GLfloat(x0), by1);
      glEnd();
      top = end;
    }
#ifdef ENABLE_GL_SHADERS
    if (isOmniScale) disableShader();
#endif
    glBindTexture(GL_TEXTURE_2D, GLuint(savedBinding));
    return true;
  }

  void OpenGLDisplay::displayFrame()
  {
#if defined(WIN32) || defined(__linux__)
    // GL viewport units are framebuffer pixels, including HiDPI/Wayland/X11.
    // Using FLTK's logical w()/h() left part of a scaled X11 backing surface
    // uncovered (desktop ghosting and bottom-left image on Arch Linux).
    int viewportW = this->pixel_w();
    int viewportH = this->pixel_h();
#else
    // Preserve the accepted Cocoa backing behavior independently.
    int viewportW = (displayParameters.pixelPerfect ? this->pixel_w() : this->w());
    int viewportH = (displayParameters.pixelPerfect ? this->pixel_h() : this->h());
#endif
    glViewport(0, 0, GLsizei(viewportW), GLsizei(viewportH));
    glPushMatrix();
    glOrtho(0.0, 1.0, 1.0, 0.0, 0.0, 1.0);

    double  x0 = 0.0;
    double  y0 = 0.0;
    double  x1 = 1.0;
    double  y1 = 1.0;
    if (displayParameters.pixelPerfect) {
      int scale = viewportW / 768;
      int sy = viewportH / 576;
      if (sy < scale)
        scale = sy;
      if (scale < 1)
        scale = 1;
      int displayW = 768 * scale;
      int displayH = 576 * scale;
      x0 = double(viewportW - displayW) / (2.0 * double(viewportW));
      y0 = double(viewportH - displayH) / (2.0 * double(viewportH));
      x1 = 1.0 - x0;
      y1 = 1.0 - y0;

      // Pixel-perfect content may not fill the viewport (fullscreen and
      // non-4:3 host surfaces). Clear the complete backing surface first so
      // the unused area is always a stable black border.
      glDisable(GL_TEXTURE_2D);
      glDisable(GL_BLEND);
      glColor4f(GLfloat(0), GLfloat(0), GLfloat(0), GLfloat(1));
      glBegin(GL_QUADS);
      glVertex2f(GLfloat(0.0), GLfloat(0.0));
      glVertex2f(GLfloat(1.0), GLfloat(0.0));
      glVertex2f(GLfloat(1.0), GLfloat(1.0));
      glVertex2f(GLfloat(0.0), GLfloat(1.0));
      glEnd();
    }
    else {
      double aspectScale = (768.0 / 576.0)
                           / ((double(this->w()) / double(this->h()))
                              * double(displayParameters.pixelAspectRatio));
      if (aspectScale > 1.0001) {
        y0 = 0.5 - (0.5 / aspectScale);
        y1 = 1.0 - y0;
        glDisable(GL_TEXTURE_2D);
        glDisable(GL_BLEND);
        glColor4f(GLfloat(0), GLfloat(0), GLfloat(0), GLfloat(1));
        glBegin(GL_QUADS);
        glVertex2f(GLfloat(0.0), GLfloat(0.0));
        glVertex2f(GLfloat(1.0), GLfloat(0.0));
        glVertex2f(GLfloat(1.0), GLfloat(y0));
        glVertex2f(GLfloat(0.0), GLfloat(y0));
        glVertex2f(GLfloat(0.0), GLfloat(y1));
        glVertex2f(GLfloat(1.0), GLfloat(y1));
        glVertex2f(GLfloat(1.0), GLfloat(1.0));
        glVertex2f(GLfloat(0.0), GLfloat(1.0));
        glEnd();
      }
      else if (aspectScale < 0.9999) {
        x0 = 0.5 - (0.5 * aspectScale);
        x1 = 1.0 - x0;
        glDisable(GL_TEXTURE_2D);
        glDisable(GL_BLEND);
        glColor4f(GLfloat(0), GLfloat(0), GLfloat(0), GLfloat(1));
        glBegin(GL_QUADS);
        glVertex2f(GLfloat(0.0), GLfloat(0.0));
        glVertex2f(GLfloat(x0), GLfloat(0.0));
        glVertex2f(GLfloat(x0), GLfloat(1.0));
        glVertex2f(GLfloat(0.0), GLfloat(1.0));
        glVertex2f(GLfloat(x1), GLfloat(0.0));
        glVertex2f(GLfloat(1.0), GLfloat(0.0));
        glVertex2f(GLfloat(1.0), GLfloat(1.0));
        glVertex2f(GLfloat(x1), GLfloat(1.0));
        glEnd();
      }
    }
    if (x0 >= x1 || y0 >= y1)
      return;

    if (displayParameters.pixelArtScale == 2 ||
        displayParameters.pixelArtScale == 4 ||
        displayParameters.pixelArtScale == 8) {
      Message_LineData **frame = lineBuffers;
      if (videoResampleEnabled && !hostPresentationPaused) {
        // Scale2x is intentionally a no-blending pixel-art filter. Keep
        // the 4-slot resampler consumption advancing, but choose one
        // completed input frame instead of mixing two pixel colors.
        const int readPos = int(ringBufferReadPos);
        double d = inputFrameRate / displayFrameRate;
        d = (d > 0.01 ? (d < 1.75 ? d : 1.75) : 0.01);
        ringBufferReadPos += d;
        while (ringBufferReadPos >= 4.0) ringBufferReadPos -= 4.0;
        frame = frameRingBuffer[readPos & 3];
      }
      if (drawFrame_pixelArt(frame, x0, y0, x1, y1)) {
        glPopMatrix();
        glFlush();
        return;
      }
    }

    GLuint  textureID_ = GLuint(textureID);
    GLint   savedTextureID = 0;
    glEnable(GL_TEXTURE_2D);
    glGetIntegerv(GL_TEXTURE_BINDING_2D, &savedTextureID);
    glBindTexture(GL_TEXTURE_2D, textureID_);
    setTextureParameters(displayParameters.displayQuality);
    if (displayParameters.pixelPerfect) {
      glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
      glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
    }
#ifdef WIN32
    // FLTK can replace the WGL context during fullscreen/resize/mode switch.
    // Refresh context-local blending pointers and reject WGL sentinel values.
    static HGLRC lastBlendContext = NULL;
    if (lastBlendContext != wglGetCurrentContext()) {
      lastBlendContext=wglGetCurrentContext();
      glBlendColor__=(PFNGLBLENDCOLORPROC) 0;
    }
    if (!Ep128EmuGLCompat::validProc(glBlendColor__)) {
      glBlendColor__=(PFNGLBLENDCOLORPROC) wglGetProcAddress("glBlendColor");
      if (!Ep128EmuGLCompat::validProc(glBlendColor__))
        glBlendColor__=(PFNGLBLENDCOLORPROC) wglGetProcAddress("glBlendColorEXT");
      if (!Ep128EmuGLCompat::validProc(glBlendColor__))
        glBlendColor__=(PFNGLBLENDCOLORPROC) 0;
    }
#endif

    if (displayParameters.displayQuality == 0 &&
        displayParameters.bufferingMode == 0) {
      // full horizontal resolution, no interlace (768x288)
      // no texture filtering or effects
      if (forceUpdateLineMask) {
        // make sure that all lines are updated at a slow rate
        for (size_t yc = 0; yc < 289; yc++) {
          if (forceUpdateLineMask & (uint8_t(1) << uint8_t((yc >> 3) & 7)))
            linesChanged[yc] = true;
        }
        forceUpdateLineMask = 0;
      }
      glDisable(GL_BLEND);
      unsigned char lineBuf1[768];
      unsigned char *curLine_ = &(lineBuf1[0]);
      for (size_t yc = 0; yc < 288; yc += 8) {
        size_t  offs;
        // quality=0 with single buffered display is special case: only those
        // lines are updated that have changed since the last frame
        for (offs = 0; offs < 8; offs++) {
          if (linesChanged[yc + offs + 1])
            break;
        }
        if (offs == 8)
          continue;
        for (offs = 0; offs < 8; offs++) {
          linesChanged[yc + offs + 1] = false;
          // decode video data
          const unsigned char *bufp = (unsigned char *) 0;
          size_t  nBytes = 0;
          size_t  lineNum = ((yc + offs + 1) << 1) + size_t(prvFrameWasOdd);
          if (lineBuffers[lineNum]) {
            lineBuffers[lineNum]->getLineData(bufp, nBytes);
            decodeLine(curLine_, bufp, nBytes);
          }
          else {
            std::memset(curLine_, 0, 768);
          }
          // build 16-bit texture:
          // full horizontal resolution, no interlace (768x8)
          uint16_t  *txtp = &(textureBuffer16[offs * 768]);
          for (size_t xc = 0; xc < 768; xc++)
            txtp[xc] = colormap(curLine_[xc]);
        }
        // load texture
        glTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, 768, 8,
                        GL_RGB, GL_UNSIGNED_SHORT_5_6_5,
                        (GLvoid *) textureBuffer16);
        // update display
        double  ycf0 = y0 + ((double(int(yc << 1)) * (1.0 / 576.0))
                             * (y1 - y0));
        double  ycf1 = y0 + ((double(int(yc << 1) + 16) * (1.0 / 576.0))
                             * (y1 - y0));
        glBegin(GL_QUADS);
        glTexCoord2f(GLfloat(0.0), GLfloat(0.001 / 8.0));
        glVertex2f(GLfloat(x0), GLfloat(ycf0));
        glTexCoord2f(GLfloat(768.0 / 1024.0), GLfloat(0.001 / 8.0));
        glVertex2f(GLfloat(x1), GLfloat(ycf0));
        glTexCoord2f(GLfloat(768.0 / 1024.0), GLfloat(7.999 / 8.0));
        glVertex2f(GLfloat(x1), GLfloat(ycf1));
        glTexCoord2f(GLfloat(0.0), GLfloat(7.999 / 8.0));
        glVertex2f(GLfloat(x0), GLfloat(ycf1));
        glEnd();
      }
      // clean up
      glBindTexture(GL_TEXTURE_2D, GLuint(savedTextureID));
      glPopMatrix();
      glFlush();
    }
    else if (displayParameters.bufferingMode != 2 ||
             hostPresentationPaused) {
      // Paused mode always renders the actual last completed lineBuffers,
      // never an older resampling-ring frame or an interpolated future.
      // A paused frame must be stable even with motion blur enabled:
      // drawing the same paused source must never keep blending old pixels.
      float   blendScale3 = (hostPresentationPaused ? 0.0f :
                             displayParameters.motionBlur);
      float   blendScale2 = (hostPresentationPaused ? 1.0f :
                             (1.0f - blendScale3) *
                              displayParameters.blendScale);
      if (!(displayParameters.bufferingMode != 0 ||
            (blendScale2 > 0.99f && blendScale2 < 1.01f &&
             blendScale3 < 0.01f))) {
        glEnable(GL_BLEND);
        glBlendColor_(GLclampf(blendScale2),
                      GLclampf(blendScale2),
                      GLclampf(blendScale2),
                      GLclampf(1.0f - blendScale3));
        glBlendFunc(GL_CONSTANT_COLOR, GL_ONE_MINUS_CONSTANT_ALPHA);
      }
      else
        glDisable(GL_BLEND);
      switch (displayParameters.displayQuality) {
      case 0:
        // full horizontal resolution, no interlace (768x288)
        // no texture filtering or effects
        drawFrame_quality0(lineBuffers, x0, y0, x1, y1, prvFrameWasOdd);
        break;
      case 1:
        // half horizontal resolution, no interlace (384x288)
        drawFrame_quality1(lineBuffers, x0, y0, x1, y1, prvFrameWasOdd);
        break;
      case 2:
        // full horizontal resolution, no interlace (768x288)
        drawFrame_quality2(lineBuffers, x0, y0, x1, y1, prvFrameWasOdd);
        break;
      case 3:
        // full horizontal resolution, interlace (768x576)
        drawFrame_quality3(lineBuffers, x0, y0, x1, y1, prvFrameWasOdd);
        break;
      case 4:
        // full horizontal resolution, interlace (768x576), TV emulation
        drawFrame_quality4(lineBuffers, x0, y0, x1, y1, prvFrameWasOdd);
        break;
      }
      // clean up
      glBindTexture(GL_TEXTURE_2D, GLuint(savedTextureID));
      glPopMatrix();
      glFlush();
    }
    else {
      // resample video input to monitor refresh rate
      int     readPosInt = int(ringBufferReadPos);
      double  readPosFrac = ringBufferReadPos - double(readPosInt);
      double  d = inputFrameRate / displayFrameRate;
      d = (d > 0.01 ? (d < 1.75 ? d : 1.75) : 0.01);
      switch ((ringBufferWritePos - readPosInt) & 3) {
      case 1:
        d = 0.0;
        readPosFrac = 0.0;
        break;
      case 2:
        d = d * 0.97;
        break;
      case 3:
        d = d * 1.04;
        break;
      case 0:
        d = d * 1.25;
        break;
      }
      ringBufferReadPos = ringBufferReadPos + d;
      if (ringBufferReadPos >= 4.0)
        ringBufferReadPos -= 4.0;
      if (readPosFrac <= 0.998) {
        glDisable(GL_BLEND);
        Message_LineData  **lineBuffers_ = frameRingBuffer[readPosInt & 3];
        bool    oddFrame_ = (lineBuffers_[100] == (Message_LineData *) 0 &&
                             lineBuffers_[101] != (Message_LineData *) 0);
        switch (displayParameters.displayQuality) {
        case 0:
          // full horizontal resolution, no interlace (768x288)
          // no texture filtering or effects
          drawFrame_quality0(lineBuffers_, x0, y0, x1, y1, oddFrame_);
          break;
        case 1:
          // half horizontal resolution, no interlace (384x288)
          drawFrame_quality1(lineBuffers_, x0, y0, x1, y1, oddFrame_);
          break;
        case 2:
          // full horizontal resolution, no interlace (768x288)
          drawFrame_quality2(lineBuffers_, x0, y0, x1, y1, oddFrame_);
          break;
        case 3:
          // full horizontal resolution, interlace (768x576)
          drawFrame_quality3(lineBuffers_, x0, y0, x1, y1, oddFrame_);
          break;
        case 4:
          // full horizontal resolution, interlace (768x576), TV emulation
          drawFrame_quality4(lineBuffers_, x0, y0, x1, y1, oddFrame_);
          break;
        }
      }
      if (readPosFrac >= 0.002) {
        if (readPosFrac <= 0.9975) {
          glEnable(GL_BLEND);
          glBlendColor_(GLclampf(1.0), GLclampf(1.0), GLclampf(1.0),
                        GLclampf(readPosFrac));
          glBlendFunc(GL_CONSTANT_ALPHA, GL_ONE_MINUS_CONSTANT_ALPHA);
        }
        else
          glDisable(GL_BLEND);
        Message_LineData  **lineBuffers_ =
            frameRingBuffer[(readPosInt + 1) & 3];
        bool    oddFrame_ = (lineBuffers_[100] == (Message_LineData *) 0 &&
                             lineBuffers_[101] != (Message_LineData *) 0);
        switch (displayParameters.displayQuality) {
        case 0:
          // full horizontal resolution, no interlace (768x288)
          // no texture filtering or effects
          drawFrame_quality0(lineBuffers_, x0, y0, x1, y1, oddFrame_);
          break;
        case 1:
          // half horizontal resolution, no interlace (384x288)
          drawFrame_quality1(lineBuffers_, x0, y0, x1, y1, oddFrame_);
          break;
        case 2:
          // full horizontal resolution, no interlace (768x288)
          drawFrame_quality2(lineBuffers_, x0, y0, x1, y1, oddFrame_);
          break;
        case 3:
          // full horizontal resolution, interlace (768x576)
          drawFrame_quality3(lineBuffers_, x0, y0, x1, y1, oddFrame_);
          break;
        case 4:
          // full horizontal resolution, interlace (768x576), TV emulation
          drawFrame_quality4(lineBuffers_, x0, y0, x1, y1, oddFrame_);
          break;
        }
      }
      // clean up
      glBindTexture(GL_TEXTURE_2D, GLuint(savedTextureID));
      glPopMatrix();
      glFlush();
    }
  }

  void OpenGLDisplay::initializeGLDisplay()
  {
#if defined(WIN32) || defined(__linux__)
    // OpenGL always addresses physical framebuffer pixels on Linux and Win32.
    glViewport(0, 0, GLsizei(this->pixel_w()), GLsizei(this->pixel_h()));
#else
    glViewport(0, 0,
               GLsizei(displayParameters.pixelPerfect ? this->pixel_w() : this->w()),
               GLsizei(displayParameters.pixelPerfect ? this->pixel_h() : this->h()));
#endif
    glPushMatrix();
    glOrtho(0.0, 1.0, 1.0, 0.0, 0.0, 1.0);
    // on first call: initialize texture
    glEnable(GL_TEXTURE_2D);
    GLuint  tmp = 0;
    glGenTextures(1, &tmp);
    textureID = (unsigned long) tmp;
    GLint   savedTextureID;
    glGetIntegerv(GL_TEXTURE_BINDING_2D, &savedTextureID);
    glBindTexture(GL_TEXTURE_2D, tmp);
    setTextureParameters(displayParameters.displayQuality);
    if (displayParameters.pixelPerfect) {
      glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
      glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
    }
    initializeTexture(displayParameters, textureSpace);
    glBindTexture(GL_TEXTURE_2D, GLuint(savedTextureID));
    // clear display
    glDisable(GL_TEXTURE_2D);
    glDisable(GL_BLEND);
    glColor4f(GLfloat(0), GLfloat(0), GLfloat(0), GLfloat(1));
    glBegin(GL_QUADS);
    glVertex2f(GLfloat(0.0), GLfloat(0.0));
    glVertex2f(GLfloat(1.0), GLfloat(0.0));
    glVertex2f(GLfloat(1.0), GLfloat(1.0));
    glVertex2f(GLfloat(0.0), GLfloat(1.0));
    glEnd();
    glPopMatrix();
  }

  void OpenGLDisplay::copyFrameToRingBuffer()
  {
    Message_LineData  **lineBuffers_ = frameRingBuffer[ringBufferWritePos];
    try {
      for (size_t yc = 0; yc < 578; yc++) {
        Message_LineData  *m = lineBuffers_[yc];
        lineBuffers_[yc] = (Message_LineData *) 0;
        if ((yc & 1) == size_t(prvFrameWasOdd) &&
            lineBuffers[yc] != (Message_LineData *) 0) {
          if (!m)
            m = allocateMessage< Message_LineData >();
          *m = *(lineBuffers[yc]);
          lineBuffers_[yc] = m;
          m = (Message_LineData *) 0;
        }
        if (m)
          deleteMessage(m);
      }
    }
    catch (std::exception) {
      for (size_t yc = 0; yc < 578; yc++) {
        if (lineBuffers_[yc]) {
          deleteMessage(lineBuffers_[yc]);
          lineBuffers_[yc] = (Message_LineData *) 0;
        }
      }
    }
    ringBufferWritePos = (ringBufferWritePos + 1) & 3;
  }

  void OpenGLDisplay::draw()
  {
    // FLTK may recreate the native OpenGL context when a GL child window is
    // hidden/shown (used by the macOS Retina backing switch) or when its GL
    // mode changes. Object names from the old context are then invalid even
    // though our cached numeric IDs are non-zero. Rebuild all context-owned
    // resources whenever FLTK reports a new context.
    if (!this->context_valid()) {
#if defined(WIN32) && defined(EP128EMU_WINPACING)
      swapControlContext = (void *) 0;
      swapControlMode = -1;
      presentationVSync = false;
      nextPresentationTime = 0.0;
#endif
      textureID = 0UL;
      scale2xTextureID = 0UL;
      shaderMode = 0;
      shaderHandle = 0UL;
      programHandle = 0UL;
      forceUpdateLineMask = 0xFF;
      forceUpdateLineCnt = 0;
      forceUpdateTimer.reset();
      redrawFlag = true;
    }
#if defined(WIN32) && defined(EP128EMU_WINPACING)
    if (winPacingEnabled())
      updatePresentationSync();
#endif
    if (!textureID)
      initializeGLDisplay();
    if (rewindGLClearPending) {
      // draw() owns a current GL context. Reset the whole texture, including
      // texels outside the actively uploaded 768-pixel source width, and the
      // current framebuffer so no future-timeline residue can survive rewind.
      GLint savedTextureID = 0;
      glEnable(GL_TEXTURE_2D);
      glGetIntegerv(GL_TEXTURE_BINDING_2D, &savedTextureID);
      glBindTexture(GL_TEXTURE_2D, GLuint(textureID));
      if (displayParameters.displayQuality < 4) {
        std::memset(textureSpace, 0, sizeof(uint16_t) * 1024 * 16);
      }
      else {
        for (size_t n = 0; n < (1024 * 16); n++)
          textureBuffer32[n] = 0x20000200U;
      }
      initializeTexture(displayParameters, textureSpace);
      glBindTexture(GL_TEXTURE_2D, GLuint(savedTextureID));
      glDisable(GL_TEXTURE_2D);
      glDisable(GL_BLEND);
      glClearColor(GLfloat(0), GLfloat(0), GLfloat(0), GLfloat(1));
      glClear(GL_COLOR_BUFFER_BIT);
      rewindGLClearPending = false;
    }
    if (this->damage() & FL_DAMAGE_EXPOSE) {
      forceUpdateLineMask = 0xFF;
      forceUpdateLineCnt = 0;
      forceUpdateTimer.reset();
      redrawFlag = true;
    }
    if (redrawFlag || (videoResampleEnabled && !hostPresentationPaused)) {
      redrawFlag = false;
      displayFrame();
      if (videoResampleEnabled && !hostPresentationPaused) {
        double  t = displayFrameRateTimer.getRealTime();
        displayFrameRateTimer.reset();
        t = (t > 0.002 ? (t < 0.25 ? t : 0.25) : 0.002);
        displayFrameRate = 1.0 / ((0.97 / displayFrameRate) + (0.03 * t));
      }
    }
  }

  void OpenGLDisplay::resetRewindOutputBuffers()
  {
    FLTKDisplay_::resetRewindOutputBuffers();

    // Keep the last complete ring-buffered frame visible while the rewind
    // renderer constructs its replacement. Clearing the ring here makes
    // resampled output display empty frames between every rewind step.
    rewindRingResetPending = true;
    // The previous timeline may still exist in the OpenGL texture/front or
    // back buffer even after all queued line messages are discarded. Clear
    // those GL-owned surfaces on the next real draw, immediately before the
    // complete replacement rewind frame is rendered. Doing this lazily keeps
    // the GL context ownership correct and avoids a visible intermediate
    // black frame.
    rewindGLClearPending = true;

    for (size_t n = 0; n < 289; n++)
      linesChanged[n] = true;
    forceUpdateLineCnt = 0;
    forceUpdateLineMask = 0xFF;
    redrawFlag = false;
    prvFrameWasOdd = false;
    lastLineNum = -2;
    noInputTimer.reset();
    displayFrameRateTimer.reset();
    inputFrameRateTimer.reset();
  }

  bool OpenGLDisplay::checkEvents()
  {
    threadLock.notify();
    while (true) {
      messageQueueMutex.lock();
      Message *m = messageQueue;
      if (m) {
        messageQueue = m->nxt;
        if (messageQueue) {
          if (!messageQueue->nxt)
            lastMessage = messageQueue;
        }
        else
          lastMessage = (Message *) 0;
      }
      messageQueueMutex.unlock();
      if (!m)
        break;
      if (EP128EMU_EXPECT(m->msgType == Message::MsgType_LineData)) {
        Message_LineData  *msg;
        msg = static_cast<Message_LineData *>(m);
        int     lineNum = msg->lineNum;
        if (lineNum >= 0 && lineNum < 578) {
          lastLineNum = lineNum;
          if ((lineNum & 1) == int(prvFrameWasOdd) &&
              lineBuffers[lineNum ^ 1] != (Message_LineData *) 0) {
            // non-interlaced mode: clear any old lines in the other field
            deleteMessage(lineBuffers[lineNum ^ 1]);
            lineBuffers[lineNum ^ 1] = (Message_LineData *) 0;
          }
          if (displayParameters.displayQuality == 0) {
            if (!displayParameters.bufferingMode) {
              // check if this line has changed
              int     lineNum_ = (lineNum & (~(int(1)))) | int(prvFrameWasOdd);
              if (lineBuffers[lineNum_] != (Message_LineData *) 0 &&
                  *(lineBuffers[lineNum_]) == *msg) {
                if (lineNum == lineNum_) {
                  deleteMessage(m);
                  continue;
                }
              }
              else {
                linesChanged[lineNum >> 1] = true;
              }
            }
          }
          if (lineBuffers[lineNum])
            deleteMessage(lineBuffers[lineNum]);
          lineBuffers[lineNum] = msg;
          continue;
        }
      }
      else if (m->msgType == Message::MsgType_FrameDone) {
        // need to update display
        messageQueueMutex.lock();
        framesPending = (framesPending > 0 ? (framesPending - 1) : 0);
        framesPendingFlag = (framesPending > 0);
        messageQueueMutex.unlock();
        redrawFlag = true;
        deleteMessage(m);
        int     yc = lastLineNum;
        prvFrameWasOdd = bool(yc & 1);
        lastLineNum = (yc & 1) - 2;
        if (yc < 576) {
          // clear any remaining lines
          yc = yc | 1;
          do {
            yc++;
            if (lineBuffers[yc]) {
              linesChanged[yc >> 1] = true;
              deleteMessage(lineBuffers[yc]);
              lineBuffers[yc] = (Message_LineData *) 0;
            }
          } while (yc < 577);
        }
        noInputTimer.reset();
        if (screenshotCallbackFlag)
          checkScreenshotCallback();
        if (rewindRingResetPending) {
          if (videoResampleEnabled) {
            // The replacement rewind frame is now complete. Replace the
            // preserved future-timeline ring atomically on the GUI thread and
            // seed every slot with the same frame, so resampling cannot blend
            // old/future frames into the newly restored image.
            for (size_t n = 0; n < 4; n++) {
              for (size_t y = 0; y < 578; y++) {
                if (frameRingBuffer[n][y]) {
                  deleteMessage(frameRingBuffer[n][y]);
                  frameRingBuffer[n][y] = (Message_LineData *) 0;
                }
              }
            }
            ringBufferReadPos = 0.0;
            ringBufferWritePos = 0;
            for (size_t n = 0; n < 4; n++)
              copyFrameToRingBuffer();
          }
          rewindRingResetPending = false;
        }
        if (videoResampleEnabled && !hostPresentationPaused) {
          double  t = inputFrameRateTimer.getRealTime();
          inputFrameRateTimer.reset();
          t = (t > 0.002 ? (t < 0.25 ? t : 0.25) : 0.002);
          inputFrameRate = 1.0 / ((0.97 / inputFrameRate) + (0.03 * t));
          if (ringBufferWritePos != int(ringBufferReadPos)) {
            // if buffer is not already full, copy current frame
            copyFrameToRingBuffer();
            continue;
          }
        }
        break;
      }
      else if (m->msgType == Message::MsgType_RewindReset) {
        deleteMessage(m);
        resetRewindOutputBuffers();
        continue;
      }
      else if (m->msgType == Message::MsgType_SetParameters) {
        Message_SetParameters *msg;
        msg = static_cast<Message_SetParameters *>(m);
        // checkEvents() is called outside Fl_Gl_Window::draw(), so FLTK does
        // not guarantee that this window's OpenGL context is current here.
        // Native macOS dialogs can change the current context; make it
        // explicit before touching any GL object/state.
        this->make_current();
        if (displayParameters.displayQuality != msg->dp.displayQuality ||
            displayParameters.bufferingMode != msg->dp.bufferingMode) {
          Fl::remove_idle(&fltkIdleCallback, (void *) this);
          if (displayParameters.bufferingMode != msg->dp.bufferingMode ||
              displayParameters.displayQuality == 4 ||
              msg->dp.displayQuality == 4) {
            // if TV emulation (quality=4) or double buffering mode
            // has changed, also need to generate a new texture ID
            deleteShader();
#ifdef WIN32
            glBlendColor__ = (PFNGLBLENDCOLORPROC) 0;
#  ifdef ENABLE_GL_SHADERS
            haveGLShaderFuncs = false;
#  endif
#endif
            if (scale2xTextureID) {
              GLuint id = GLuint(scale2xTextureID);
              scale2xTextureID = 0UL;
              glDeleteTextures(1, &id);
            }
            GLuint  oldTextureID = GLuint(textureID);
            textureID = 0UL;
            if (oldTextureID)
              glDeleteTextures(1, &oldTextureID);
#if defined(WIN32) && defined(EP128EMU_WINPACING)
            // Return the previous interval before FLTK replaces the drawable.
            if (winPacingEnabled() && swapIntervalChanged) {
              const bool wasResampling = videoResampleEnabled;
              videoResampleEnabled = false;
              swapControlMode = -1;
              updatePresentationSync();
              videoResampleEnabled = wasResampling;
            }
#endif
            this->mode(FL_RGB
                       | (msg->dp.bufferingMode != 0 ? FL_DOUBLE : FL_SINGLE));
            // mode() may recreate/invalidate the native GL context.
            this->make_current();
            if (oldTextureID) {
              oldTextureID = 0U;
              glGenTextures(1, &oldTextureID);
              textureID = (unsigned long) oldTextureID;
            }
            Fl::focus(this);
          }
          if (msg->dp.bufferingMode == 2) {
            videoResampleEnabled = true;
#if defined(WIN32) && defined(EP128EMU_WINPACING)
            presentationTimer.reset();
            nextPresentationTime = 0.0;
            swapControlContext = (void *) 0;
            swapControlMode = -1;
            presentationVSync = false;
#endif
            if (!hostPresentationPaused)
              Fl::add_idle(&fltkIdleCallback, (void *) this);
            displayFrameRateTimer.reset();
            inputFrameRateTimer.reset();
          }
          else {
            videoResampleEnabled = false;
#if defined(WIN32) && defined(EP128EMU_WINPACING)
            if (winPacingEnabled() && swapIntervalChanged) {
              swapControlMode = -1;
              updatePresentationSync();
            }
#endif
            for (size_t n = 0; n < 4; n++) {
              for (size_t yc = 0; yc < 578; yc++) {
                Message *m_ = frameRingBuffer[n][yc];
                if (m_) {
                  frameRingBuffer[n][yc] = (Message_LineData *) 0;
                  std::free(m_);
                }
              }
            }
          }
          // reset texture
          if (msg->dp.displayQuality < 4) {
            std::memset(textureSpace, 0, sizeof(uint16_t) * 1024 * 16);
          }
          else {
            for (size_t n = 0; n < (1024 * 16); n++)
              textureBuffer32[n] = 0x20000200U;
          }
          glEnable(GL_TEXTURE_2D);
          GLint   savedTextureID;
          glGetIntegerv(GL_TEXTURE_BINDING_2D, &savedTextureID);
          glBindTexture(GL_TEXTURE_2D, GLuint(textureID));
          setTextureParameters(msg->dp.displayQuality);
          initializeTexture(msg->dp, textureSpace);
          glBindTexture(GL_TEXTURE_2D, GLuint(savedTextureID));
        }
        displayParameters = msg->dp;
        if (displayParameters.displayQuality > 1) {
          colormap.setParams(displayParameters);
          if (displayParameters.displayQuality > 3)
            colormap32.setParams(displayParameters);
        }
        else {
          DisplayParameters tmp_dp(displayParameters);
          tmp_dp.lineShade = 1.0f;
          colormap.setParams(tmp_dp);
        }
        for (size_t yc = 0; yc < 289; yc++)
          linesChanged[yc] = true;
      }
      deleteMessage(m);
    }
    if (noInputTimer.getRealTime() > 0.5) {
      noInputTimer.reset(0.25);
      if (videoResampleEnabled && !hostPresentationPaused)
        copyFrameToRingBuffer();
      redrawFlag = true;
      if (screenshotCallbackFlag)
        checkScreenshotCallback();
    }
    if (forceUpdateTimer.getRealTime() >= 0.15) {
      forceUpdateLineMask |= (uint8_t(1) << forceUpdateLineCnt);
      forceUpdateLineCnt++;
      forceUpdateLineCnt &= uint8_t(7);
      forceUpdateTimer.reset();
    }
#if defined(WIN32) && defined(EP128EMU_WINPACING)
    if (winPacingEnabled() && videoResampleEnabled && !hostPresentationPaused) {
      const double now = presentationTimer.getRealTime();
      if (presentationVSync) {
        // A driver can report swap interval 1 without actually blocking.
        // Leave a small margin below one refresh for genuine VSync, but
        // bound the rate if the driver returns immediately.
        if (now < nextPresentationTime) return false;
        nextPresentationTime = now + presentationInterval * 0.9;
        return true;
      }
      if (now < nextPresentationTime)
        return false;
      nextPresentationTime += presentationInterval;
      if (nextPresentationTime <= now)
        nextPresentationTime = now + presentationInterval;
      return true;
    }
#endif
    return (redrawFlag | (videoResampleEnabled && !hostPresentationPaused));
  }

  int OpenGLDisplay::handle(int event)
  {
    return fltkEventCallback(fltkEventCallbackUserData, event);
  }

#ifndef ENABLE_GL_SHADERS
  void OpenGLDisplay::setDisplayParameters(const DisplayParameters& dp)
  {
    DisplayParameters dp_(dp);
    if (dp_.displayQuality >= 4)
      dp_.displayQuality = 3;
    FLTKDisplay_::setDisplayParameters(dp_);
  }
#endif

}       // namespace Ep128Emu

