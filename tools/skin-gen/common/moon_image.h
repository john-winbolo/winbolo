/*
 * Copyright (c) 1998-2026 John Morrison.
 *
 * This program is free software; you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation; either version 3 of the License, or
 * (at your option) any later version.
 *
 * This program is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 * GNU General Public License for more details.
 *
 * You should have received a copy of the GNU General Public License
 * along with this program.  If not, see <https://www.gnu.org/licenses/>.
 */

/* A full moon seen by day, made from nothing: the near side's dark seas
 * (maria) where they lie on the real moon, the pale highlands round them
 * pitted with craters that have bright rims, the bright young craters
 * Tycho, Copernicus, Kepler and Aristarchus with rays running out from
 * them, and the disc a little darker towards its edge. Pale, as the moon is
 * in a blue sky, and a little see-through, so the sky's blue tints its
 * seas. North is up; the east of the moon, where Mare Crisium lies, is to
 * the right, as a northern viewer sees it.
 *
 * moonImageWrite(path, side) writes it as a side x side RGBA PNG (side a
 * power of two, 256 for the skins) on a clear background, with a clear edge
 * of a few pixels as the 3D view's sky images need. It needs
 * stb_image_write.h, included before this header. Header only: each skin
 * generator includes it once. */

#ifndef SKIN_GEN_MOON_IMAGE_H
#define SKIN_GEN_MOON_IMAGE_H

#include <math.h>
#include <stdint.h>
#include <stdlib.h>

#define MOON_PI 3.14159265358979323846

static uint32_t moonHash(int x, int y, uint32_t seed) {
  uint32_t h = (uint32_t)x * 374761393u + (uint32_t)y * 668265263u +
               seed * 2246822519u;
  h = (h ^ (h >> 13)) * 1274126177u;
  return h ^ (h >> 16);
}

static double moonRand01(int x, int y, uint32_t seed) {
  return (moonHash(x, y, seed) & 0xffffffu) / 16777216.0;
}

static double moonNoise(double x, double y, uint32_t seed) {
  int ix = (int)floor(x), iy = (int)floor(y);
  double fx = x - ix, fy = y - iy;
  fx = fx * fx * (3.0 - 2.0 * fx);
  fy = fy * fy * (3.0 - 2.0 * fy);
  double a = moonRand01(ix, iy, seed), b = moonRand01(ix + 1, iy, seed);
  double c = moonRand01(ix, iy + 1, seed), d = moonRand01(ix + 1, iy + 1, seed);
  return (a + (b - a) * fx) * (1.0 - fy) + (c + (d - c) * fx) * fy;
}

static double moonFbm(double x, double y, uint32_t seed, int layers) {
  double n = 0.0, w = 0.5, total = 0.0;
  for (int i = 0; i < layers; i++) {
    n += moonNoise(x, y, seed + (uint32_t)i * 101u) * w;
    total += w;
    x = x * 2.03 + 17.1;
    y = y * 2.03 + 5.3;
    w *= 0.5;
  }
  return n / total;
}

static double moonSmooth(double e0, double e1, double x) {
  double t = (x - e0) / (e1 - e0);
  t = t < 0.0 ? 0.0 : t > 1.0 ? 1.0 : t;
  return t * t * (3.0 - 2.0 * t);
}

/* A point on the moon from its latitude and longitude, in degrees: x east
 * (right), y north (up), z towards the viewer. */
static void moonPoint(double lat, double lon, double p[3]) {
  double a = lat * MOON_PI / 180.0, o = lon * MOON_PI / 180.0;
  p[0] = cos(a) * sin(o);
  p[1] = sin(a);
  p[2] = cos(a) * cos(o);
}

/* The angle between two points on the moon, in degrees. */
static double moonApart(const double a[3], const double b[3]) {
  double d = a[0] * b[0] + a[1] * b[1] + a[2] * b[2];
  d = d > 1.0 ? 1.0 : d < -1.0 ? -1.0 : d;
  return acos(d) * 180.0 / MOON_PI;
}

/* A sea: its middle, its half sizes east-west and north-south, in degrees
 * of the moon's surface, and how dark it is, 0..1. */
typedef struct {
  double lat, lon, rx, ry, dark;
} MoonSea;

static const MoonSea kMoonSeas[] = {
    {33.0, -16.0, 19.0, 15.0, 1.00},  /* Imbrium */
    {28.0, 17.5, 10.0, 9.0, 0.95},    /* Serenitatis */
    {8.5, 31.0, 13.0, 10.0, 0.95},    /* Tranquillitatis */
    {1.0, 21.0, 7.0, 5.0, 0.80},      /* Tranquillitatis' west bay */
    {17.0, 59.0, 7.5, 8.5, 1.00},     /* Crisium */
    {-7.8, 51.3, 9.0, 11.0, 0.85},    /* Fecunditatis */
    {-15.2, 35.5, 5.5, 6.0, 0.85},    /* Nectaris */
    {20.0, -57.0, 16.0, 26.0, 0.80},  /* Oceanus Procellarum, north */
    {-2.0, -45.0, 14.0, 14.0, 0.75},  /* Oceanus Procellarum, south */
    {-21.3, -16.6, 11.0, 9.0, 0.85},  /* Nubium */
    {-24.4, -38.6, 6.0, 6.0, 0.90},   /* Humorum */
    {-10.0, -23.0, 7.0, 6.0, 0.70},   /* Cognitum */
    {7.5, -31.0, 8.0, 7.0, 0.65},     /* Insularum */
    {13.3, 3.6, 5.0, 4.0, 0.80},      /* Vaporum */
    {54.0, -32.0, 14.0, 5.0, 0.70},   /* Frigoris, west */
    {57.0, -5.0, 12.0, 4.5, 0.70},    /* Frigoris, middle */
    {59.0, 22.0, 14.0, 4.0, 0.65},    /* Frigoris, east */
    {1.0, -2.0, 3.5, 3.0, 0.70},      /* Sinus Medii */
    {44.0, -31.0, 4.0, 3.5, 0.75},    /* Sinus Iridum */
    {-20.0, -51.0, 5.0, 6.0, 0.60},   /* Mare Nubium's west shore */
    {2.0, 86.0, 5.0, 10.0, 0.75},     /* Smythii, on the east edge */
    {-28.0, -90.0, 5.0, 12.0, 0.60},  /* Orientale's rim, the west edge */
};
#define MOON_SEAS (int)(sizeof(kMoonSeas) / sizeof(kMoonSeas[0]))

/* A bright young crater with rays: its middle, its radius and how far its
 * rays run, in degrees, and how bright it and they are. */
typedef struct {
  double lat, lon, r, reach, bright;
} MoonRayCrater;

static const MoonRayCrater kMoonRayCraters[] = {
    {-43.3, -11.2, 2.4, 55.0, 1.00},  /* Tycho */
    {9.6, -20.1, 2.6, 22.0, 0.75},    /* Copernicus */
    {8.1, -38.0, 1.4, 13.0, 0.60},    /* Kepler */
    {23.7, -47.4, 1.2, 8.0, 0.80},    /* Aristarchus */
    {-8.9, 61.1, 1.3, 10.0, 0.45},    /* Langrenus */
    {-17.0, 51.0, 0.7, 14.0, 0.45},   /* Messier, its rays east */
    {-11.0, -38.5, 0.9, 6.0, 0.35},   /* a small one by Mare Cognitum */
    {29.0, 21.0, 0.7, 5.0, 0.30},     /* Bessel's bright spot */
};
#define MOON_RAY_CRATERS \
  (int)(sizeof(kMoonRayCraters) / sizeof(kMoonRayCraters[0]))

/* How much of a sea covers a point, 0..1, with a ragged shore. */
static double moonSeaCover(const double p[3], double lat, double lon) {
  double cover = 0.0;
  for (int i = 0; i < MOON_SEAS; i++) {
    const MoonSea *s = &kMoonSeas[i];
    double dLon = lon - s->lon;
    if (dLon > 180.0) dLon -= 360.0;
    if (dLon < -180.0) dLon += 360.0;
    double dx = dLon * cos(lat * MOON_PI / 180.0) / s->rx;
    double dy = (lat - s->lat) / s->ry;
    double d = sqrt(dx * dx + dy * dy);
    /* The shore pushed in and out by noise, so the seas are not ovals. */
    double ragged = (moonFbm(p[0] * 9.0 + 3.0, p[1] * 9.0 + 7.0, 11u + i, 4) -
                     0.5) * 1.2;
    double c = (1.0 - moonSmooth(0.60, 1.10, d + ragged)) * s->dark;
    if (c > cover) cover = c;
  }
  return cover;
}

/* The scattered craters: for each of a few sizes, one crater may stand in
 * each cell of a grid on the moon's face; returns how much brighter (rim,
 * > 0) or darker (floor, < 0) the point is. */
static double moonCraters(double lat, double lon, double sea) {
  static const struct {
    double cell, chance, rMin, rMax;
    uint32_t seed;
  } kSizes[] = {
      {14.0, 0.55, 2.0, 5.0, 301u},
      {7.0, 0.60, 1.0, 2.5, 401u},
      {3.5, 0.45, 0.5, 1.3, 501u},
      {1.8, 0.30, 0.3, 0.7, 601u},
  };
  double here[3];
  moonPoint(lat, lon, here);
  double shade = 0.0;
  for (size_t k = 0; k < sizeof(kSizes) / sizeof(kSizes[0]); k++) {
    double cell = kSizes[k].cell;
    int cx = (int)floor(lon / cell), cy = (int)floor(lat / cell);
    for (int oy = -1; oy <= 1; oy++) {
      for (int ox = -1; ox <= 1; ox++) {
        int gx = cx + ox, gy = cy + oy;
        uint32_t seed = kSizes[k].seed;
        if (moonRand01(gx, gy, seed) > kSizes[k].chance) continue;
        double cLon = (gx + 0.15 + 0.7 * moonRand01(gx, gy, seed + 1u)) * cell;
        double cLat = (gy + 0.15 + 0.7 * moonRand01(gx, gy, seed + 2u)) * cell;
        if (cLat > 88.0 || cLat < -88.0) continue;
        double t = moonRand01(gx, gy, seed + 3u);
        double r = kSizes[k].rMin + (kSizes[k].rMax - kSizes[k].rMin) * t * t;
        double c[3];
        moonPoint(cLat, cLon, c);
        double d = moonApart(here, c) / r;
        if (d > 1.4) continue;
        /* Fewer and fainter craters on the seas, which are younger. */
        double keep = 1.0 - 0.75 * sea;
        double rim = exp(-pow((d - 1.0) / 0.18, 2.0)) * 0.09;
        double floorDark = (1.0 - moonSmooth(0.55, 0.95, d)) * -0.06;
        /* A little shading across it all the same: lit from the west a
         * touch, as the light is never quite behind the viewer. */
        double across = (here[0] - c[0]) / (r * MOON_PI / 180.0);
        double relief = d < 1.0 ? across * 0.05 : 0.0;
        shade += (rim + floorDark + relief) * keep;
      }
    }
  }
  return shade;
}

/* How much the rays of the bright craters brighten a point, and the craters
 * themselves. */
static double moonRays(double lat, double lon) {
  double here[3];
  moonPoint(lat, lon, here);
  double bright = 0.0;
  for (int i = 0; i < MOON_RAY_CRATERS; i++) {
    const MoonRayCrater *k = &kMoonRayCraters[i];
    double c[3];
    moonPoint(k->lat, k->lon, c);
    double d = moonApart(here, c);
    if (d > k->reach + k->r) continue;
    /* The crater: a bright ring and a bright floor, with a dark halo just
     * outside, as Tycho has. */
    double rr = d / k->r;
    double crater = exp(-pow((rr - 1.0) / 0.25, 2.0)) * 0.55 +
                    (1.0 - moonSmooth(0.0, 0.9, rr)) * 0.30 -
                    exp(-pow((rr - 1.6) / 0.35, 2.0)) * 0.10;
    /* The rays: which way from the crater the point is, as an angle round
     * it, picks rays by noise round a circle, thin and many. */
    double east[3] = {c[2], 0.0, -c[0]};
    double el = sqrt(east[0] * east[0] + east[2] * east[2]);
    if (el < 1e-6) { east[0] = 1.0; el = 1.0; }
    east[0] /= el; east[2] /= el;
    double north[3]; /* c x east */
    north[0] = c[1] * east[2] - c[2] * east[1];
    north[1] = c[2] * east[0] - c[0] * east[2];
    north[2] = c[0] * east[1] - c[1] * east[0];
    double ve = here[0] * east[0] + here[1] * east[1] + here[2] * east[2];
    double vn = here[0] * north[0] + here[1] * north[1] + here[2] * north[2];
    double angle = atan2(vn, ve);
    double ca = cos(angle) * 3.0, sa = sin(angle) * 3.0;
    double spokes = moonNoise(ca + 3.0 * i, sa + 1.7, 900u + i) * 0.65 +
                    moonNoise(ca * 2.7 + 9.0, sa * 2.7 + 2.0 * i, 950u + i) * 0.35;
    double ray = moonSmooth(0.36, 0.78, spokes);
    /* Broken along their length into feathery streaks. */
    ray *= 0.5 + 0.5 * moonFbm(here[0] * 30.0 + i, here[1] * 30.0, 970u, 3);
    double run = 1.0 - moonSmooth(k->r * 1.5, k->reach, d);
    double start = moonSmooth(k->r * 0.9, k->r * 1.8, d);
    bright += (crater + ray * run * start * 1.0) * k->bright;
  }
  return bright;
}

/* Writes the moon to path, side pixels square. False if it cannot. */
static int moonImageWrite(const char *path, int side) {
  uint8_t *px = (uint8_t *)calloc((size_t)side * (size_t)side * 4u, 1);
  if (px == NULL) return 0;
  /* The disc fills the image but for a clear edge of 4 pixels. */
  const double radius = side * 0.5 - 4.0;
  const double mid = side * 0.5;
  const int samples = 3; /* per pixel each way, for a smooth edge */
  for (int y = 0; y < side; y++) {
    for (int x = 0; x < side; x++) {
      double sum[3] = {0.0, 0.0, 0.0}, cover = 0.0;
      for (int sy = 0; sy < samples; sy++) {
        for (int sx = 0; sx < samples; sx++) {
          double u = (x + (sx + 0.5) / samples - mid) / radius;
          double v = (mid - (y + (sy + 0.5) / samples)) / radius;
          double rr = u * u + v * v;
          if (rr >= 1.0) continue;
          double z = sqrt(1.0 - rr);
          double lat = asin(v) * 180.0 / MOON_PI;
          double lon = atan2(u, z) * 180.0 / MOON_PI;
          double p[3] = {u, v, z};
          /* The highlands, pale and mottled; the seas darker and smoother,
           * with a faint pattern of their own. */
          double mottle = moonFbm(u * 14.0 + 40.0, v * 14.0 + 40.0, 7u, 5);
          double fine = moonFbm(u * 60.0, v * 60.0, 9u, 3);
          double sea = moonSeaCover(p, lat, lon);
          double land = 0.80 + 0.14 * (mottle - 0.5) * 2.0 + 0.05 * (fine - 0.5);
          double seaTone = 0.46 + 0.12 * (mottle - 0.5) * 2.0 +
                           0.03 * (fine - 0.5);
          double albedo = land + (seaTone - land) * sea;
          albedo += moonCraters(lat, lon, sea) * 0.45;
          albedo += moonRays(lat, lon) * 0.40;
          /* A little darker towards the edge. */
          albedo *= 0.80 + 0.20 * sqrt(z);
          albedo = albedo < 0.0 ? 0.0 : albedo > 1.0 ? 1.0 : albedo;
          /* Pale, as by day: the darkest seas no darker than a light grey,
           * and a faint warm tint in the seas and cool in the highlands. */
          double pale = 0.36 + 0.64 * albedo;
          sum[0] += pale * (1.0 + 0.015 * sea);
          sum[1] += pale;
          sum[2] += pale * (1.02 - 0.03 * sea);
          cover += 1.0;
        }
      }
      uint8_t *o = px + ((size_t)y * side + x) * 4u;
      if (cover <= 0.0) continue;
      for (int c = 0; c < 3; c++) {
        double v = sum[c] / cover;
        v = v < 0.0 ? 0.0 : v > 1.0 ? 1.0 : v;
        o[c] = (uint8_t)(v * 255.0 + 0.5);
      }
      /* A little see-through, as the moon is by day: the sky tints it. */
      double a = cover / (samples * samples) * 0.88;
      o[3] = (uint8_t)(a * 255.0 + 0.5);
    }
  }
  int ok = stbi_write_png(path, side, side, 4, px, side * 4);
  free(px);
  return ok != 0;
}

#endif /* SKIN_GEN_MOON_IMAGE_H */
