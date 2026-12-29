// engine_inline.h -- what each game's engine/inline.h has word for word: the offset accessor, the C library's maths under the shared
// files' names, CMatrix's rows. Included by inline.h (the end of engine.h); asi-headers.py reads it with inline.h (a body here wins
// over a thunk). Own code.
#pragma once
#include <cmath>

template<class T> inline T &AsiAt(const void *p, int off) { return *(T *)((char *)p + off); }
inline float &DoorAngle(void *door) { return AsiAt<float>(door, 0xC); }	// CDoor::m_fAngle, the same place in every game

// ---- maths: the C library's functions under the names the shared files use
inline float Abs(float v) { return std::fabs(v); }
inline float Sqrt(float v) { return std::sqrt(v); }
inline float Sin(float a) { return std::sin(a); }
inline float Cos(float a) { return std::cos(a); }
inline float Asin(float v) { return std::asin(v); }
inline float Acos(float v) { return std::acos(v); }
inline float Atan2(float y, float x) { return std::atan2(y, x); }
inline float sq(float v) { return v * v; }

// ---- CMatrix: right, up, forward and position are the rows of the RenderWare matrix at its start
inline CVector &CMatrix::GetRight(void) { return *(CVector *)&rx; }
inline const CVector &CMatrix::GetRight(void) const { return *(const CVector *)&rx; }
inline CVector &CMatrix::GetUp(void) { return *(CVector *)&ux; }
inline const CVector &CMatrix::GetUp(void) const { return *(const CVector *)&ux; }
inline CVector &CMatrix::GetForward(void) { return *(CVector *)&fx; }
inline const CVector &CMatrix::GetForward(void) const { return *(const CVector *)&fx; }
inline CVector &CMatrix::GetPosition(void) { return *(CVector *)&px; }
inline const CVector &CMatrix::GetPosition(void) const { return *(const CVector *)&px; }
inline CVector
Multiply3x3(const CMatrix &m, const CVector &v)
{
	return m.GetRight() * v.x + m.GetForward() * v.y + m.GetUp() * v.z;
}
inline CVector
Multiply3x3(const CVector &v, const CMatrix &m)
{
	return CVector(DotProduct(v, m.GetRight()), DotProduct(v, m.GetForward()), DotProduct(v, m.GetUp()));
}
inline CVector operator*(const CMatrix &m, const CVector &v) { return Multiply3x3(m, v) + m.GetPosition(); }
