// Tetrahedral interpolation in an n x n x n colour cube (the method Resolve and
// most grading tools use for 3D LUTs). Table layout: red varies fastest, then
// green, then blue; every node holds 3 floats. Inputs are 0..1.
#pragma once

namespace oc {

inline void tetra3(const float* t, int n, float x, float y, float z, float* o) {
  const float s = (float)(n - 1);
  float fx = x * s, fy = y * s, fz = z * s;
  int ix = (int)fx, iy = (int)fy, iz = (int)fz;
  if (ix > n - 2) ix = n - 2;
  if (iy > n - 2) iy = n - 2;
  if (iz > n - 2) iz = n - 2;
  if (ix < 0) ix = 0;
  if (iy < 0) iy = 0;
  if (iz < 0) iz = 0;
  const float dx = fx - ix, dy = fy - iy, dz = fz - iz;
  const int sx = 3, sy = 3 * n, sz = 3 * n * n;
  const float* p = t + ix * sx + iy * sy + iz * sz;
  const float* c000 = p;
  const float* c100 = p + sx;
  const float* c010 = p + sy;
  const float* c001 = p + sz;
  const float* c110 = p + sx + sy;
  const float* c101 = p + sx + sz;
  const float* c011 = p + sy + sz;
  const float* c111 = p + sx + sy + sz;
  float w0, w1, w2, w3;
  const float *a, *b, *c, *d;
  if (dx >= dy) {
    if (dy >= dz) {  // x >= y >= z
      w0 = 1 - dx; w1 = dx - dy; w2 = dy - dz; w3 = dz;
      a = c000; b = c100; c = c110; d = c111;
    } else if (dx >= dz) {  // x >= z > y
      w0 = 1 - dx; w1 = dx - dz; w2 = dz - dy; w3 = dy;
      a = c000; b = c100; c = c101; d = c111;
    } else {  // z > x >= y
      w0 = 1 - dz; w1 = dz - dx; w2 = dx - dy; w3 = dy;
      a = c000; b = c001; c = c101; d = c111;
    }
  } else {
    if (dx >= dz) {  // y > x >= z
      w0 = 1 - dy; w1 = dy - dx; w2 = dx - dz; w3 = dz;
      a = c000; b = c010; c = c110; d = c111;
    } else if (dy >= dz) {  // y >= z > x
      w0 = 1 - dy; w1 = dy - dz; w2 = dz - dx; w3 = dx;
      a = c000; b = c010; c = c011; d = c111;
    } else {  // z > y > x
      w0 = 1 - dz; w1 = dz - dy; w2 = dy - dx; w3 = dx;
      a = c000; b = c001; c = c011; d = c111;
    }
  }
  o[0] = w0 * a[0] + w1 * b[0] + w2 * c[0] + w3 * d[0];
  o[1] = w0 * a[1] + w1 * b[1] + w2 * c[1] + w3 * d[1];
  o[2] = w0 * a[2] + w1 * b[2] + w2 * c[2] + w3 * d[2];
}

}  // namespace oc
