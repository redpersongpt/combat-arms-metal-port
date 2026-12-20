/* game/compat/d3dx9math.h - <d3dx9math.h> for the game modules: the D3DX math of native/d3d9metal
 * (through the <d3dx9.h> shell) plus the few helpers the game uses that it does not provide. */
#ifndef LTGAME_D3DX9MATH_H
#define LTGAME_D3DX9MATH_H
#include <d3dx9.h>

/* PatternObject / PatternObjectFX (Hermite spline paths) */
inline D3DXVECTOR3 *D3DXVec3Hermite(D3DXVECTOR3 *o, const D3DXVECTOR3 *p1, const D3DXVECTOR3 *t1,
                                    const D3DXVECTOR3 *p2, const D3DXVECTOR3 *t2, FLOAT s)
{
    FLOAT s2 = s * s, s3 = s2 * s;
    FLOAT h1 = 2.0f * s3 - 3.0f * s2 + 1.0f, h2 = -2.0f * s3 + 3.0f * s2, h3 = s3 - 2.0f * s2 + s, h4 = s3 - s2;
    D3DXVECTOR3 r(h1 * p1->x + h2 * p2->x + h3 * t1->x + h4 * t2->x,
                  h1 * p1->y + h2 * p2->y + h3 * t1->y + h4 * t2->y,
                  h1 * p1->z + h2 * p2->z + h3 * t1->z + h4 * t2->z);
    *o = r;
    return o;
}
#endif
