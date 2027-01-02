#ifndef EP128EMU_SCANLINE_FILTER_HPP
#define EP128EMU_SCANLINE_FILTER_HPP

// Integrate the periodic mask over a framebuffer pixel. Fade frequencies
// above Nyquist to avoid coarse bands when fewer than two pixels fit a line.
#define EP128EMU_SCANLINE_GLSL \
  "float epScanline(float phase) {\n" \
  "  float span = max(0.5 * fwidth(phase), 0.0001);\n" \
  "  float average = sin(min(span, 3.14159265359)) / span;\n" \
  "  float visible = 1.0 - smoothstep(1.57079632679, 3.14159265359, span);\n" \
  "  return 0.5 - 0.5 * cos(phase) * average * visible;\n" \
  "}\n"

#endif
