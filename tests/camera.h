/* UE3-style camera: row vectors, clip.w = view depth, near plane 10 */
#include <math.h>
static void camera(float *m, double x, double y, double z, double yaw, double aspect) {
    double f=1.3, c=cos(yaw), s=sin(yaw);             /* forward (c,s,0) right (-s,c,0) up (0,0,1) */
    double r[4][3]={{-s,0,c},{c,0,s},{0,1,0},{0,0,0}}; /* right, up, forward per world axis */
    double p[3]={x,y,z}; for(int k=0;k<3;k++) r[3][k]=-(p[0]*r[0][k]+p[1]*r[1][k]+p[2]*r[2][k]);
    for(int i=0;i<4;i++){ m[i*4]=(float)(r[i][0]*f); m[i*4+1]=(float)(r[i][1]*f*aspect); m[i*4+2]=(float)(r[i][2]-(i==3?10:0)); m[i*4+3]=(float)r[i][2]; }
}
