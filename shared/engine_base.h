// engine_base.h -- what each game's engine/base.h has word for word: the basic types, the plain maths macros, RenderWare's plain types
// and the maths classes (CVector2D, CVector, CRGBA, CRect). Included by base.h at its types; asi-headers.py reads it as part of base.h
// (a class defined here is left out of engine.h). Own code.
#pragma once
#include <stdint.h>
#include <stddef.h>
#include <math.h>

typedef uint8_t uint8;
typedef int8_t int8;
typedef uint16_t uint16;
typedef int16_t int16;
typedef uint32_t uint32;
typedef int32_t int32;
typedef uint64_t uint64;
typedef int64_t int64;
typedef uint16_t wchar;

#define nil nullptr
#define ARRAY_SIZE(a) (sizeof(a) / sizeof(*(a)))
#define PI 3.14159265358979323846f
#define TWOPI (PI * 2)
#define HALFPI (PI / 2)
// plain maths, written here
#define DEGTORAD(x) ((x) * (PI / 180.0f))
#define RADTODEG(x) ((x) * (180.0f / PI))
template<class T> constexpr T AsiSquare(T v) { return v * v; }
#define SQR(x) AsiSquare(x)
#define Min(a, b) ((a) < (b) ? (a) : (b))
#define Max(a, b) ((a) > (b) ? (a) : (b))
#define Clamp(v, lo, hi) ((v) < (lo) ? (lo) : (v) > (hi) ? (hi) : (v))

// RenderWare's types by RenderWare's public names (as plugin-sdk's rw/ headers have them); only the plain ones are laid out here
struct RwV2d { float x, y; };
struct RwV3d { float x, y, z; };
struct RwRGBA { uint8 red, green, blue, alpha; };
struct RwMatrix { RwV3d right; uint32 flags; RwV3d up; uint32 pad1; RwV3d at; uint32 pad2; RwV3d pos; uint32 pad3; };
struct RwObject;
struct RwFrame;
struct RpClump;
struct RpAtomic;
struct RwCamera;
struct RwRaster;
struct RwTexture;
struct RpGeometry;
struct RpHAnimHierarchy;
typedef int RwInt32;
typedef unsigned int RwUInt32;
typedef unsigned char RwUInt8;
typedef float RwReal;
typedef RpAtomic *(*RpAtomicCallBack)(RpAtomic *, void *);
typedef intptr_t intptr;
typedef uintptr_t uintptr;
typedef uint8 bool8;
typedef ptrdiff_t ssize_t;
typedef int GLint;	// OpenGL's own (shared/coop.cpp reads the viewport for the screen capture)

struct CVector2D {
	float x, y;
	CVector2D() = default;
	CVector2D(float x, float y) : x(x), y(y) {}
	float MagnitudeSqr() const { return x * x + y * y; }
	float Magnitude() const { return sqrtf(MagnitudeSqr()); }
	void Normalise() { float m = Magnitude(); if(m > 0) { x /= m; y /= m; } else x = 1; }
	CVector2D operator-(const CVector2D &o) const { return CVector2D(x - o.x, y - o.y); }
	CVector2D operator+(const CVector2D &o) const { return CVector2D(x + o.x, y + o.y); }
	CVector2D operator*(float f) const { return CVector2D(x * f, y * f); }
};

struct CVector {
	float x, y, z;
	CVector() = default;
	CVector(float x, float y, float z) : x(x), y(y), z(z) {}
	CVector(const RwV3d &v) : x(v.x), y(v.y), z(v.z) {}
	CVector(const CVector2D &v, float z = 0) : x(v.x), y(v.y), z(z) {}
	operator RwV3d() const { RwV3d v = { x, y, z }; return v; }
	operator RwV3d &() { return *(RwV3d *)this; }
	operator CVector2D() const { return CVector2D(x, y); }
	float MagnitudeSqr() const { return x * x + y * y + z * z; }
	float Magnitude() const { return sqrtf(MagnitudeSqr()); }
	float MagnitudeSqr2D() const { return x * x + y * y; }
	float Magnitude2D() const { return sqrtf(MagnitudeSqr2D()); }
	float Heading() const { return atan2f(-x, y); }
	void Normalise() { float m = Magnitude(); if(m > 0) { x /= m; y /= m; z /= m; } else x = 1; }
	CVector operator-() const { return CVector(-x, -y, -z); }
	CVector operator+(const CVector &o) const { return CVector(x + o.x, y + o.y, z + o.z); }
	CVector operator-(const CVector &o) const { return CVector(x - o.x, y - o.y, z - o.z); }
	CVector operator*(float f) const { return CVector(x * f, y * f, z * f); }
	CVector operator/(float f) const { return CVector(x / f, y / f, z / f); }
	CVector &operator+=(const CVector &o) { x += o.x; y += o.y; z += o.z; return *this; }
	CVector &operator-=(const CVector &o) { x -= o.x; y -= o.y; z -= o.z; return *this; }
	CVector &operator*=(float f) { x *= f; y *= f; z *= f; return *this; }
	CVector &operator/=(float f) { x /= f; y /= f; z /= f; return *this; }
	bool operator==(const CVector &o) const { return x == o.x && y == o.y && z == o.z; }
	bool operator!=(const CVector &o) const { return !(*this == o); }
};
inline CVector operator*(float f, const CVector &v) { return v * f; }
inline float DotProduct(const CVector &a, const CVector &b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
inline CVector
CrossProduct(const CVector &a, const CVector &b)
{
	return CVector(a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x);
}

struct CRGBA {
	uint8 r, g, b, a;
	CRGBA() = default;
	CRGBA(uint8 r, uint8 g, uint8 b, uint8 a) : r(r), g(g), b(b), a(a) {}
	bool operator==(const CRGBA &o) const { return r == o.r && g == o.g && b == o.b && a == o.a; }
};

struct CRect {
	float left, bottom, right, top;	// as the game names them: `bottom` is the smaller y
	CRect() = default;
	CRect(float l, float t, float r, float b) : left(l), bottom(t), right(r), top(b) {}
};
