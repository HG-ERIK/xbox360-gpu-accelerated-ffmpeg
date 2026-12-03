float4 ExportBase : register( c0 );
float4 W : register( c1 );
float4 K01 : register( c2 );
#define NORMAL \
    float tc0 = tcb - 1; \
    on = tcb > 0 ? on : 0; \
    float4 tc = tc0 + ap + aq; \
    float4 dl = clamp( floor( d * 0.5 + ( p1 - q1 ) * 0.125 + 0.5 ), -tc, tc ) * on; \
    float4 avg = floor( ( p0 + q0 ) * 0.5 + 0.5 ); \
    p1 += clamp( floor( ( p2 + avg ) * 0.5 ) - p1, -tc0, tc0 ) * ( ap * on ); \
    q1 += clamp( floor( ( q2 + avg ) * 0.5 ) - q1, -tc0, tc0 ) * ( aq * on ); \
    p0 = clamp( p0 + dl, 0, 255 ); q0 = clamp( q0 - dl, 0, 255 );
#define TESTS \
  float4 d = q0 - p0; \
  float4 m = min( min( alpha - abs( d ), beta - abs( p1 - p0 ) ), beta - abs( q1 - q0 ) ); \
  float4 on = m > 0 ? 1 : 0; \
  float4 ap = ( beta - abs( p2 - p0 ) ) > 0 ? 1 : 0, aq = ( beta - abs( q2 - q0 ) ) > 0 ? 1 : 0;
void EdgeN( inout float4 p2, inout float4 p1, inout float4 p0, inout float4 q0, inout float4 q1, inout float4 q2,
            float alpha, float beta, float tcb )
{
  TESTS
  NORMAL
}
void EdgeS( float4 p3, inout float4 p2, inout float4 p1, inout float4 p0, inout float4 q0, inout float4 q1,
            inout float4 q2, float4 q3, float alpha, float beta )
{
  TESTS
  float4 sm = ( floor( alpha * 0.25 ) + 2 - abs( d ) ) > 0 ? on : 0;
  float4 sp = sm * ap, sq = sm * aq;
  float4 t = p1 + p0 + q0, u = q1 + q0 + p0;
  float4 wp0 = floor( ( 2 * p1 + p0 + q1 ) * 0.25 + 0.5 ), wq0 = floor( ( 2 * q1 + q0 + p1 ) * 0.25 + 0.5 );
  float4 sp0 = floor( ( p2 + 2 * t + q1 ) * 0.125 + 0.5 ), sq0 = floor( ( q2 + 2 * u + p1 ) * 0.125 + 0.5 );
  float4 sp1 = floor( ( p2 + t ) * 0.25 + 0.5 ), sq1 = floor( ( q2 + u ) * 0.25 + 0.5 );
  float4 sp2 = floor( ( 2 * p3 + 3 * p2 + t ) * 0.125 + 0.5 ), sq2 = floor( ( 2 * q3 + 3 * q2 + u ) * 0.125 + 0.5 );
  p0 += on * ( wp0 - p0 ) + sp * ( sp0 - wp0 ); q0 += on * ( wq0 - q0 ) + sq * ( sq0 - wq0 );
  p1 += sp * ( sp1 - p1 ); q1 += sq * ( sq1 - q1 );
  p2 += sp * ( sp2 - p2 ); q2 += sq * ( sq2 - q2 );
}
void CEdge( float4 p1, inout float4 p0, inout float4 q0, float4 q1, float alpha, float beta, float4 tcl )
{
  float4 d = q0 - p0;
  float4 m = min( min( alpha - abs( d ), beta - abs( p1 - p0 ) ), beta - abs( q1 - q0 ) );
  float4 on = m > 0 ? ( tcl > 0 ? 1 : 0 ) : 0;
  float4 dl = clamp( floor( d * 0.5 + ( p1 - q1 ) * 0.125 + 0.5 ), -tcl, tcl );
  float4 np = clamp( p0 + dl, 0, 255 ), nq = clamp( q0 - dl, 0, 255 );
  float4 sp = floor( ( 2 * p1 + p0 + q1 ) * 0.25 + 0.5 ), sq = floor( ( 2 * q1 + q0 + p1 ) * 0.25 + 0.5 );
  p0 += on * ( ( tcl > 200 ? sp : np ) - p0 ); q0 += on * ( ( tcl > 200 ? sq : nq ) - q0 );
}
[maxtempreg(64)]
void main( int index : INDEX )
{
  float jn = index + W.x;
  float4 jP;
  asm { vfetch jP, jn, position3 };
  float Y = jP.x * 256 + jP.y, mx = jP.w;
  float4 jA, jB, jT;
  asm { vfetch jA, jn, position0
 vfetch jB, jn, position1
 vfetch jT, jn, position2 };
  float rb = floor( jP.z / 4 ), g = jP.z - 4 * rb, rs = rb + 1;
  float base = W.z + g * 16;
  float y_wm4 = Y + rs * -4, t_wm4 = floor( y_wm4 / 16 );
  float a_wm4 = base + ( ( mx + t_wm4 ) * 68 + t_wm4 ) * 64 + y_wm4 - 16 * t_wm4;
  float4 wm4;
  asm { vfetch wm4, a_wm4, texcoord0 };
  float y_wm3 = Y + rs * -3, t_wm3 = floor( y_wm3 / 16 );
  float a_wm3 = base + ( ( mx + t_wm3 ) * 68 + t_wm3 ) * 64 + y_wm3 - 16 * t_wm3;
  float4 wm3;
  asm { vfetch wm3, a_wm3, texcoord0 };
  float y_wm2 = Y + rs * -2, t_wm2 = floor( y_wm2 / 16 );
  float a_wm2 = base + ( ( mx + t_wm2 ) * 68 + t_wm2 ) * 64 + y_wm2 - 16 * t_wm2;
  float4 wm2;
  asm { vfetch wm2, a_wm2, texcoord0 };
  float y_wm1 = Y + rs * -1, t_wm1 = floor( y_wm1 / 16 );
  float a_wm1 = base + ( ( mx + t_wm1 ) * 68 + t_wm1 ) * 64 + y_wm1 - 16 * t_wm1;
  float4 wm1;
  asm { vfetch wm1, a_wm1, texcoord0 };
  float y_w0 = Y + rs * 0, t_w0 = floor( y_w0 / 16 );
  float a_w0 = base + ( ( mx + t_w0 ) * 68 + t_w0 ) * 64 + y_w0 - 16 * t_w0;
  float4 w0;
  asm { vfetch w0, a_w0, texcoord0 };
  float y_w1 = Y + rs * 1, t_w1 = floor( y_w1 / 16 );
  float a_w1 = base + ( ( mx + t_w1 ) * 68 + t_w1 ) * 64 + y_w1 - 16 * t_w1;
  float4 w1;
  asm { vfetch w1, a_w1, texcoord0 };
  float y_w2 = Y + rs * 2, t_w2 = floor( y_w2 / 16 );
  float a_w2 = base + ( ( mx + t_w2 ) * 68 + t_w2 ) * 64 + y_w2 - 16 * t_w2;
  float4 w2;
  asm { vfetch w2, a_w2, texcoord0 };
  float y_w3 = Y + rs * 3, t_w3 = floor( y_w3 / 16 );
  float a_w3 = base + ( ( mx + t_w3 ) * 68 + t_w3 ) * 64 + y_w3 - 16 * t_w3;
  float4 w3;
  asm { vfetch w3, a_w3, texcoord0 };
  float y_w4 = Y + rs * 4, t_w4 = floor( y_w4 / 16 );
  float a_w4 = base + ( ( mx + t_w4 ) * 68 + t_w4 ) * 64 + y_w4 - 16 * t_w4;
  float4 w4;
  asm { vfetch w4, a_w4, texcoord0 };
  float y_w5 = Y + rs * 5, t_w5 = floor( y_w5 / 16 );
  float a_w5 = base + ( ( mx + t_w5 ) * 68 + t_w5 ) * 64 + y_w5 - 16 * t_w5;
  float4 w5;
  asm { vfetch w5, a_w5, texcoord0 };
  float y_w6 = Y + rs * 6, t_w6 = floor( y_w6 / 16 );
  float a_w6 = base + ( ( mx + t_w6 ) * 68 + t_w6 ) * 64 + y_w6 - 16 * t_w6;
  float4 w6;
  asm { vfetch w6, a_w6, texcoord0 };
  float y_w7 = Y + rs * 7, t_w7 = floor( y_w7 / 16 );
  float a_w7 = base + ( ( mx + t_w7 ) * 68 + t_w7 ) * 64 + y_w7 - 16 * t_w7;
  float4 w7;
  asm { vfetch w7, a_w7, texcoord0 };
  float y_w8 = Y + rs * 8, t_w8 = floor( y_w8 / 16 );
  float a_w8 = base + ( ( mx + t_w8 ) * 68 + t_w8 ) * 64 + y_w8 - 16 * t_w8;
  float4 w8;
  asm { vfetch w8, a_w8, texcoord0 };
  float y_w9 = Y + rs * 9, t_w9 = floor( y_w9 / 16 );
  float a_w9 = base + ( ( mx + t_w9 ) * 68 + t_w9 ) * 64 + y_w9 - 16 * t_w9;
  float4 w9;
  asm { vfetch w9, a_w9, texcoord0 };
  float y_w10 = Y + rs * 10, t_w10 = floor( y_w10 / 16 );
  float a_w10 = base + ( ( mx + t_w10 ) * 68 + t_w10 ) * 64 + y_w10 - 16 * t_w10;
  float4 w10;
  asm { vfetch w10, a_w10, texcoord0 };
  float y_w11 = Y + rs * 11, t_w11 = floor( y_w11 / 16 );
  float a_w11 = base + ( ( mx + t_w11 ) * 68 + t_w11 ) * 64 + y_w11 - 16 * t_w11;
  float4 w11;
  asm { vfetch w11, a_w11, texcoord0 };
  float y_w12 = Y + rs * 12, t_w12 = floor( y_w12 / 16 );
  float a_w12 = base + ( ( mx + t_w12 ) * 68 + t_w12 ) * 64 + y_w12 - 16 * t_w12;
  float4 w12;
  asm { vfetch w12, a_w12, texcoord0 };
  float y_w13 = Y + rs * 13, t_w13 = floor( y_w13 / 16 );
  float a_w13 = base + ( ( mx + t_w13 ) * 68 + t_w13 ) * 64 + y_w13 - 16 * t_w13;
  float4 w13;
  asm { vfetch w13, a_w13, texcoord0 };
  float y_w14 = Y + rs * 14, t_w14 = floor( y_w14 / 16 );
  float a_w14 = base + ( ( mx + t_w14 ) * 68 + t_w14 ) * 64 + y_w14 - 16 * t_w14;
  float4 w14;
  asm { vfetch w14, a_w14, texcoord0 };
  float y_w15 = Y + rs * 15, t_w15 = floor( y_w15 / 16 );
  float a_w15 = base + ( ( mx + t_w15 ) * 68 + t_w15 ) * 64 + y_w15 - 16 * t_w15;
  float4 w15;
  asm { vfetch w15, a_w15, texcoord0 };
  if ( jT.w > 254.5 ) {
    EdgeS( wm4, wm3, wm2, wm1, w0, w1, w2, w3, jA.w, jB.w );
  } else {
    EdgeN( wm3, wm2, wm1, w0, w1, w2, jA.w, jB.w, jT.w );
  }
  EdgeN( w1, w2, w3, w4, w5, w6, jA.z, jB.z, jT.z );
  EdgeN( w5, w6, w7, w8, w9, w10, jA.y, jB.y, jT.y );
  EdgeN( w9, w10, w11, w12, w13, w14, jA.x, jB.x, jT.x );
  if ( jA.w > 0 )
  {
  asm { alloc export=1
 mad eA, a_wm3, K01, ExportBase
 mov eM0, wm3
 };
  asm { alloc export=1
 mad eA, a_wm2, K01, ExportBase
 mov eM0, wm2
 };
  asm { alloc export=1
 mad eA, a_wm1, K01, ExportBase
 mov eM0, wm1
 };
  }
  asm { alloc export=1
 mad eA, a_w0, K01, ExportBase
 mov eM0, w0
 };
  asm { alloc export=1
 mad eA, a_w1, K01, ExportBase
 mov eM0, w1
 };
  asm { alloc export=1
 mad eA, a_w2, K01, ExportBase
 mov eM0, w2
 };
  asm { alloc export=1
 mad eA, a_w3, K01, ExportBase
 mov eM0, w3
 };
  asm { alloc export=1
 mad eA, a_w4, K01, ExportBase
 mov eM0, w4
 };
  asm { alloc export=1
 mad eA, a_w5, K01, ExportBase
 mov eM0, w5
 };
  asm { alloc export=1
 mad eA, a_w6, K01, ExportBase
 mov eM0, w6
 };
  asm { alloc export=1
 mad eA, a_w7, K01, ExportBase
 mov eM0, w7
 };
  asm { alloc export=1
 mad eA, a_w8, K01, ExportBase
 mov eM0, w8
 };
  asm { alloc export=1
 mad eA, a_w9, K01, ExportBase
 mov eM0, w9
 };
  asm { alloc export=1
 mad eA, a_w10, K01, ExportBase
 mov eM0, w10
 };
  asm { alloc export=1
 mad eA, a_w11, K01, ExportBase
 mov eM0, w11
 };
  asm { alloc export=1
 mad eA, a_w12, K01, ExportBase
 mov eM0, w12
 };
  asm { alloc export=1
 mad eA, a_w13, K01, ExportBase
 mov eM0, w13
 };
  asm { alloc export=1
 mad eA, a_w14, K01, ExportBase
 mov eM0, w14
 };
}
