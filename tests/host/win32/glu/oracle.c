/* Independent numerical, pixel-store, geometry and callback oracles.
 * SPDX-License-Identifier: MIT */
#include <w32/gl_client.h>
#include <w32/glu32.h>
#include <assert.h>
#include <math.h>
#include <stdio.h>
#include <string.h>
extern int glu_fail_after;
extern unsigned glu_heap_live(void);
static double matrix[16];
static unsigned gl_vertices,gl_normals,gl_texcoords;
static double min_z,max_z;
static GLint store[12];
static const GLenum store_names[]={GL_PACK_ALIGNMENT,GL_PACK_ROW_LENGTH,GL_PACK_SKIP_ROWS,
  GL_PACK_SKIP_PIXELS,GL_PACK_LSB_FIRST,GL_PACK_SWAP_BYTES,GL_UNPACK_ALIGNMENT,
  GL_UNPACK_ROW_LENGTH,GL_UNPACK_SKIP_ROWS,GL_UNPACK_SKIP_PIXELS,GL_UNPACK_LSB_FIRST,GL_UNPACK_SWAP_BYTES};
static struct {int w,h; unsigned char data[256];} levels[16];
static unsigned uploads;
static int context=1;
HGLRC W32API wglGetCurrentContext(void) { return context ? (HGLRC)1 : 0; }
void W32API glGetIntegerv(GLenum n,GLint *v) {
  if(n==GL_MAX_TEXTURE_SIZE) { *v=256;return; }
  for(unsigned i=0;i<12;i++)if(n==store_names[i]) { *v=store[i];return; }
  assert(0);
}
void W32API glPixelStorei(GLenum n,GLint v) {
  for(unsigned i=0;i<12;i++)if(n==store_names[i]) { store[i]=v;return; }
  assert(0);
}
const GLubyte *W32API glGetString(GLenum n) { assert(n==GL_VERSION);return (const GLubyte *)"1.1 CiukiOS oracle"; }
void W32API glGetTexLevelParameteriv(GLenum t,GLint l,GLenum n,GLint *v) {
  (void)t;(void)l;assert(n==GL_TEXTURE_WIDTH);*v=0; /* use max-size fallback */
}
void W32API glTexImage2D(GLenum t,GLint l,GLint internal,GLsizei w,GLsizei h,GLint border,GLenum f,GLenum type,const void *p) {
  (void)internal;assert(!border);
  if(t==GL_PROXY_TEXTURE_2D || t==GL_PROXY_TEXTURE_1D)return;
  assert(t==GL_TEXTURE_2D || t==GL_TEXTURE_1D);
  assert(l>=0 && l<16 && w*h*4<=256 && p && (type==GL_UNSIGNED_BYTE || type==GL_UNSIGNED_SHORT));
  int components=f==GL_RGB ? 3 : f==GL_RGBA ? 4 : 1;
  int element=type==GL_UNSIGNED_SHORT ? 2 : 1;
  int row=store[7] ? store[7] : w;
  int stride=(row*components*element+store[6]-1)&~(store[6]-1);
  const unsigned char *src=p;
  src+=store[8]*stride+store[9]*components*element;
  levels[l].w=w;levels[l].h=h;
  for(int y=0;y<h;y++)for(int x=0;x<w*components;x++)
    levels[l].data[y*w*components+x]=element==1 ? src[y*stride+x] : ((const unsigned short *)(src+y*stride))[x]/257;
  uploads++;
}
void W32API glTexImage1D(GLenum t,GLint l,GLint i,GLsizei w,GLint b,GLenum f,GLenum type,const void *p) {
  glTexImage2D(t,l,i,w,1,b,f,type,p);
}
void W32API glMultMatrixd(const GLdouble *m) {
  double result[16]={0};
  for(unsigned c=0;c<4;c++)for(unsigned r=0;r<4;r++)for(unsigned k=0;k<4;k++)
    result[c*4+r]+=matrix[k*4+r]*m[c*4+k];
  memcpy(matrix,result,sizeof(matrix));
}
void W32API glMultMatrixf(const GLfloat *m) { double d[16];for(unsigned i=0;i<16;i++)d[i]=m[i];glMultMatrixd(d); }
static void identity(void) { memset(matrix,0,sizeof(matrix));matrix[0]=matrix[5]=matrix[10]=matrix[15]=1; }
void W32API glTranslated(double x,double y,double z) {
  double m[16]={1,0,0,0,0,1,0,0,0,0,1,0,x,y,z,1};glMultMatrixd(m);
}
void W32API glTranslatef(float x,float y,float z) { glTranslated(x,y,z); }
void W32API glScalef(float x,float y,float z) { double m[16]={x,0,0,0,0,y,0,0,0,0,z,0,0,0,0,1};glMultMatrixd(m); }
void W32API glOrtho(double l,double r,double b,double t,double n,double f) {
  double m[16]={2/(r-l),0,0,0,0,2/(t-b),0,0,0,0,-2/(f-n),0,-(r+l)/(r-l),-(t+b)/(t-b),-(f+n)/(f-n),1};glMultMatrixd(m);
}
void W32API glBegin(GLenum m) { assert(m<=GL_POLYGON); }
void W32API glEnd(void) {}
void W32API glVertex3f(float x,float y,float z) {
  assert(isfinite(x)&&isfinite(y)&&isfinite(z));
  if(!gl_vertices || z<min_z)min_z=z;
  if(!gl_vertices || z>max_z)max_z=z;
  gl_vertices++;
}
void W32API glNormal3f(float x,float y,float z) { assert(isfinite(x)&&isfinite(y)&&isfinite(z));gl_normals++; }
void W32API glTexCoord2f(float s,float t) { assert(isfinite(s)&&isfinite(t));gl_texcoords++; }
static void close_to(double a,double b,double tolerance) { assert(fabs(a-b)<tolerance); }
static void projection(void) {
  identity();gluPerspective(90,2,1,11);
  close_to(matrix[0],0.5,1e-12);close_to(matrix[5],1,1e-12);
  close_to(matrix[10],-1.2,1e-12);close_to(matrix[14],-2.2,1e-12);
  assert(matrix[11]==-1 && matrix[15]==0);
  double projection[16];memcpy(projection,matrix,sizeof(matrix));
  identity();gluLookAt(0,0,5,0,0,0,0,1,0);close_to(matrix[14],-5,1e-6);
  GLint v[4]={13,29,640,480};
  for(int i=-4;i<=4;i++) {
    double x,y,z,a,b,c;
    assert(gluProject(i*0.1,i*0.2,-1,matrix,projection,v,&x,&y,&z));
    assert(gluUnProject(x,y,z,matrix,projection,v,&a,&b,&c));
    close_to(a,i*0.1,1e-10);close_to(b,i*0.2,1e-10);close_to(c,-1,1e-10);
  }
  double zero[16]={0},x=17,y=18,z=19;
  assert(!gluUnProject(1,2,3,zero,zero,v,&x,&y,&z));
  assert(!gluProject(1,2,3,zero,zero,v,&x,&y,&z));
  identity();gluOrtho2D(-2,2,-4,4);close_to(matrix[0],0.5,1e-12);close_to(matrix[5],0.25,1e-12);
  identity();gluPickMatrix(333,269,320,240,v);close_to(matrix[0],2,1e-6);close_to(matrix[5],2,1e-6);
  double before[16];memcpy(before,matrix,sizeof(matrix));gluPickMatrix(1,2,0,3,v);assert(!memcmp(before,matrix,sizeof(matrix)));
  puts("PASS projection matrix, look-at, pick, project/unproject and singular oracles");
}
static void pixels(void) {
  memset(store,0,sizeof(store));store[0]=store[6]=4;
  unsigned char rgb[24]={255,0,0,255,0,0,255,0,0,11,22,33,255,0,0,255,0,0,255,0,0,44,55,66};
  GLint saved[12];memcpy(saved,store,sizeof(saved));
  assert(!gluBuild2DMipmaps(GL_TEXTURE_2D,3,3,2,GL_RGB,GL_UNSIGNED_BYTE,rgb));
  assert(uploads==3 && levels[0].w==4 && levels[0].h==2 && levels[1].w==2 && levels[1].h==1 && levels[2].w==1);
  for(unsigned l=0;l<3;l++)for(int i=0;i<levels[l].w*levels[l].h*3;i++) {
    if(levels[l].data[i]!=(i%3 ? 0 : 255))fprintf(stderr,"mip level %u byte %d got %u expected %u\n",l,i,levels[l].data[i],i%3 ? 0 : 255);
    assert(levels[l].data[i]==(i%3 ? 0 : 255));
  }
  assert(!memcmp(saved,store,sizeof(saved)));
  uploads=0;assert(!gluBuild1DMipmaps(GL_TEXTURE_1D,GL_RGB,4,GL_RGB,GL_UNSIGNED_BYTE,rgb));assert(uploads==3 && levels[2].w==1);
  unsigned char in[16]={0,0,0,255, 64,64,64,255, 128,128,128,255, 64,64,64,255},out[32];
  memset(out,0xa5,sizeof(out));glPixelStorei(GL_PACK_SKIP_PIXELS,1);glPixelStorei(GL_PACK_SKIP_ROWS,1);glPixelStorei(GL_PACK_ROW_LENGTH,2);
  assert(!gluScaleImage(GL_RGBA,2,2,GL_UNSIGNED_BYTE,in,1,1,GL_UNSIGNED_BYTE,out));
  assert(out[12]==64 && out[13]==64 && out[14]==64 && out[15]==255 && out[11]==0xa5 && out[16]==0xa5);
  glPixelStorei(GL_PACK_SKIP_PIXELS,0);glPixelStorei(GL_PACK_SKIP_ROWS,0);glPixelStorei(GL_PACK_ROW_LENGTH,0);
  float fin[4]={0,1,1,0},fout[1]={-1};
  assert(!gluScaleImage(GL_LUMINANCE,2,2,GL_FLOAT,fin,1,1,GL_FLOAT,fout));close_to(fout[0],0.5,0.0001);
  unsigned short packed=0xf800;
  unsigned char unpacked[4]={0};
  assert(!gluScaleImage(GL_RGB,1,1,GL_UNSIGNED_SHORT_5_6_5,&packed,1,1,GL_UNSIGNED_BYTE,unpacked));
  assert(unpacked[0]==255 && !unpacked[1] && !unpacked[2]);
  assert(gluBuild2DMipmaps(GL_TEXTURE_2D,3,4097,2,GL_RGB,GL_UNSIGNED_BYTE,rgb)==GLU_INVALID_VALUE);
  assert(gluBuild2DMipmaps(GL_TEXTURE_1D,3,2,2,GL_RGB,GL_UNSIGNED_BYTE,rgb)==GLU_INVALID_ENUM);
  assert(gluScaleImage(0xffff,1,1,GL_UNSIGNED_BYTE,in,1,1,GL_UNSIGNED_BYTE,out)==GLU_INVALID_ENUM);
  glPixelStorei(GL_UNPACK_ROW_LENGTH,0x7fffffff);
  assert(gluScaleImage(GL_RGBA,1,1,GL_UNSIGNED_BYTE,in,1,1,GL_UNSIGNED_BYTE,out)==GLU_INVALID_VALUE);
  glPixelStorei(GL_UNPACK_ROW_LENGTH,0);
  for(int n=0;n<12;n++) {
    glu_fail_after=n;
    int rc=gluBuild2DMipmaps(GL_TEXTURE_2D,3,3,2,GL_RGB,GL_UNSIGNED_BYTE,rgb);
    assert(rc==0 || rc==GLU_OUT_OF_MEMORY);glu_fail_after=-1;
    assert(glu_heap_live()==0);assert(!memcmp(saved,store,sizeof(saved)));
  }
  context=0;assert(gluScaleImage(GL_RGBA,1,1,GL_UNSIGNED_BYTE,in,1,1,GL_UNSIGNED_BYTE,out)==GL_OUT_OF_MEMORY);context=1;
  puts("PASS mip levels, NPOT, RGB alignment, pack offsets, typed scaling, bounds and OOM restoration");
}
static unsigned last_error,callbacks,combines,begins,ends;
static GLenum expected_mode=GL_TRIANGLES;
static double tri[3][3],area,generated[256][3];
static void *cookie=(void *)0x1234;
static void W32API tess_error(GLenum e,void *data) { assert(data==cookie || !data);last_error=e; }
static void W32API quad_error(GLenum e) { last_error=e; }
static void W32API tess_begin(GLenum mode,void *data) { assert(data==cookie && mode==expected_mode);begins++; }
static void W32API tess_edge(GLboolean boundary,void *data) { (void)boundary;assert(data==cookie); }
static void W32API tess_end(void *data) { assert(data==cookie);ends++; }
static void W32API tess_vertex(void *vertex,void *data) {
  assert(vertex && data==cookie);memcpy(tri[callbacks%3],vertex,sizeof(tri[0]));callbacks++;
  if(callbacks%3==0)area+=fabs((tri[1][0]-tri[0][0])*(tri[2][1]-tri[0][1])-(tri[2][0]-tri[0][0])*(tri[1][1]-tri[0][1]))/2;
}
static void W32API tess_combine(double coords[3],void *data[4],float weight[4],void **out,void *polygon) {
  assert(polygon==cookie && combines<256);double sum=0;
  for(unsigned i=0;i<4;i++) { sum+=weight[i];if(weight[i])assert(data[i]); }
  close_to(sum,1,1e-5);memcpy(generated[combines],coords,sizeof(generated[0]));*out=generated[combines++];
}
static GLUtesselator *new_tess(void) {
  GLUtesselator *t=gluNewTess();assert(t);
  gluTessCallback(t,GLU_TESS_BEGIN_DATA,(void(W32API *)(void))tess_begin);
  gluTessCallback(t,GLU_TESS_VERTEX_DATA,(void(W32API *)(void))tess_vertex);
  gluTessCallback(t,GLU_TESS_END_DATA,(void(W32API *)(void))tess_end);
  gluTessCallback(t,GLU_TESS_EDGE_FLAG_DATA,(void(W32API *)(void))tess_edge);
  gluTessCallback(t,GLU_TESS_ERROR_DATA,(void(W32API *)(void))tess_error);
  last_error=callbacks=combines=begins=ends=0;area=0;
  return t;
}
static void contour(GLUtesselator *t,double p[][3],unsigned n) {
  gluTessBeginContour(t);for(unsigned i=0;i<n;i++)gluTessVertex(t,p[i],p[i]);gluTessEndContour(t);
}
static void tessellation(void) {
  double outer[4][3]={{0,0,0},{4,0,0},{4,4,0},{0,4,0}};
  double hole[4][3]={{1,1,0},{1,3,0},{3,3,0},{3,1,0}};
  GLUtesselator *t=new_tess();gluTessBeginPolygon(t,cookie);contour(t,outer,4);contour(t,hole,4);gluTessEndPolygon(t);
  close_to(area,12,1e-8);assert(!last_error && begins==ends && callbacks%3==0);gluDeleteTess(t);
  t=new_tess();gluTessNormal(t,0,0,1);gluTessProperty(t,GLU_TESS_WINDING_RULE,GLU_TESS_WINDING_NEGATIVE);
  gluTessBeginPolygon(t,cookie);contour(t,outer,4);gluTessEndPolygon(t);assert(!callbacks);gluDeleteTess(t);
  t=new_tess();gluTessNormal(t,0,0,1);gluTessProperty(t,GLU_TESS_WINDING_RULE,GLU_TESS_WINDING_POSITIVE);
  gluTessBeginPolygon(t,cookie);contour(t,outer,4);gluTessEndPolygon(t);close_to(area,16,1e-8);gluDeleteTess(t);
  t=new_tess();expected_mode=GL_LINE_LOOP;gluTessProperty(t,GLU_TESS_BOUNDARY_ONLY,1);
  gluTessBeginPolygon(t,cookie);contour(t,outer,4);contour(t,hole,4);gluTessEndPolygon(t);
  assert(callbacks==8 && begins==2 && ends==2);gluDeleteTess(t);expected_mode=GL_TRIANGLES;
  double bow[4][3]={{0,0,0},{2,2,0},{0,2,0},{2,0,0}};
  t=new_tess();gluTessBeginPolygon(t,cookie);contour(t,bow,4);gluTessEndPolygon(t);
  assert(last_error==GLU_TESS_NEED_COMBINE_CALLBACK && !callbacks);gluDeleteTess(t);
  t=new_tess();gluTessCallback(t,GLU_TESS_COMBINE_DATA,(void(W32API *)(void))tess_combine);
  gluTessBeginPolygon(t,cookie);contour(t,bow,4);gluTessEndPolygon(t);
  assert(combines && !last_error);close_to(area,2,1e-8);gluDeleteTess(t);
  t=new_tess();gluTessEndPolygon(t);assert(last_error==GLU_TESS_MISSING_BEGIN_POLYGON);gluDeleteTess(t);
  t=new_tess();gluTessProperty(t,GLU_TESS_WINDING_RULE,NAN);assert(last_error==GLU_INVALID_VALUE);
  gluTessNormal(t,NAN,0,1);assert(last_error==GLU_INVALID_VALUE);
  gluTessProperty(t,GLU_TESS_WINDING_RULE,-1);assert(last_error==GLU_INVALID_VALUE);
  gluTessBeginPolygon(t,cookie);gluTessBeginContour(t);double bad[3]={NAN,0,0};gluTessVertex(t,bad,bad);
  gluTessEndContour(t);gluTessEndPolygon(t);assert(last_error==GLU_INVALID_VALUE && !callbacks);
  gluTessBeginPolygon(t,cookie);contour(t,outer,4);gluTessEndPolygon(t);assert(callbacks==6);gluDeleteTess(t);
  t=new_tess();gluTessBeginPolygon(t,cookie);gluTessBeginContour(t);double huge[3]={1e151,0,0};
  gluTessVertex(t,huge,huge);assert(last_error==GLU_TESS_COORD_TOO_LARGE);
  gluTessEndContour(t);gluTessEndPolygon(t);gluDeleteTess(t);
  t=new_tess();gluTessBeginPolygon(t,cookie);gluTessBeginContour(t);
  for(unsigned i=0;i<8193;i++)gluTessVertex(t,outer[0],outer[0]);
  gluTessEndContour(t);gluTessEndPolygon(t);assert(last_error==GLU_OUT_OF_MEMORY && !callbacks);gluDeleteTess(t);
  assert(glu_heap_live()==0);
  /* Exhaust each allocation site reached by a polygon with a hole. */
  for(int n=0;n<160;n++) {
    t=new_tess();glu_fail_after=n;
    gluTessBeginPolygon(t,cookie);contour(t,outer,4);contour(t,hole,4);gluTessEndPolygon(t);
    glu_fail_after=-1;
    /* A failed sweep must leave the same object reusable, not merely
     * reclaimable by DeleteTess. */
    last_error=callbacks=0;area=0;
    gluTessBeginPolygon(t,cookie);contour(t,outer,4);gluTessEndPolygon(t);
    assert(!last_error && callbacks==6);close_to(area,16,1e-8);
    gluDeleteTess(t);
    if(glu_heap_live())fprintf(stderr,"tess fail allocation %d leaves %u blocks\n",n,glu_heap_live());
    assert(glu_heap_live()==0);
  }
  puts("PASS tessellation holes, intersection combine/data callbacks, malformed recovery and vertex bound");
}
static void quadrics(void) {
  GLUquadric *q=gluNewQuadric();assert(q);gluQuadricCallback(q,GLU_ERROR,(void(W32API *)(void))quad_error);
  gl_vertices=gl_normals=gl_texcoords=0;gluQuadricTexture(q,1);gluSphere(q,1,16,8);
  assert(gl_vertices>100 && gl_normals && gl_texcoords);close_to(min_z,-1,1e-6);close_to(max_z,1,1e-6);
  gluCylinder(q,1,0.5,2,16,4);gluDisk(q,0,1,16,4);gluPartialDisk(q,0.2,1,16,4,0,90);
  gluQuadricOrientation(q,GLU_INSIDE);gluQuadricDrawStyle(q,GLU_LINE);gluSphere(q,1,12,6);
  gluQuadricDrawStyle(q,GLU_POINT);gluCylinder(q,1,1,1,12,2);
  last_error=0;gluSphere(q,-1,16,8);assert(last_error==GLU_INVALID_VALUE);
  last_error=0;gluSphere(q,NAN,16,8);assert(last_error==GLU_INVALID_VALUE);
  last_error=0;gluCylinder(q,1,1,1,12,0x7fffffff);assert(last_error==GLU_INVALID_VALUE);
  gluQuadricNormals(q,0xffff);assert(last_error==GLU_INVALID_ENUM);gluDeleteQuadric(q);
  glu_fail_after=0;assert(!gluNewQuadric());glu_fail_after=0;assert(!gluNewTess());glu_fail_after=-1;
  assert(glu_heap_live()==0);
  assert(gluCheckExtension((const GLubyte *)"FOO",(const GLubyte *)"FOOBAR FOO BAZ"));
  assert(!gluCheckExtension((const GLubyte *)"FOO",(const GLubyte *)"FOOBAR"));
  assert(!gluCheckExtension((const GLubyte *)"",(const GLubyte *)"FOO"));
  assert(gluErrorString(GLU_TESS_NEED_COMBINE_CALLBACK) && !gluErrorString(0xffff));
  assert(gluErrorUnicodeStringEXT(GLU_INVALID_ENUM)[0]=='i');
  puts("PASS quadric geometry, styles, normals, texture coordinates, errors, allocation and utility strings");
}
int main(void) { setvbuf(stdout,0,_IONBF,0);projection();pixels();tessellation();quadrics();return 0; }
