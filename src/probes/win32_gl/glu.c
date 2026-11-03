/* Authored, non-commercial GLU client, shared by host and guest exercise.
 * SPDX-License-Identifier: MIT */
#include <w32/gl_client.h>
#include <w32/glu32.h>
static unsigned errors, vertices;
static void W32API begin(GLenum mode) { glBegin(mode); }
static void W32API vertex(void *p) { vertices++;glVertex3dv(p); }
static void W32API end(void) { glEnd(); }
static void W32API error(GLenum code) { (void)code;errors++; }
static int near(double a,double b) { double d=a-b;return d>-1e-6 && d<1e-6; }
unsigned w32_glu_exercise(unsigned *coverage,unsigned *checksum) {
  unsigned failures=0;
  GLdouble identity[16]={1,0,0,0,0,1,0,0,0,0,1,0,0,0,0,1};
  GLint viewport[4]={4,8,100,200};
  GLdouble x,y,z;
  if (!gluProject(0,0,0,identity,identity,viewport,&x,&y,&z) ||
      !near(x,54) || !near(y,108) || !near(z,0.5)) failures|=1;
  if (!gluUnProject(54,108,0.5,identity,identity,viewport,&x,&y,&z) ||
      !near(x,0) || !near(y,0) || !near(z,0)) failures|=2;
  glMatrixMode(GL_PROJECTION);glLoadIdentity();gluPerspective(60,1,1,10);
  glMatrixMode(GL_MODELVIEW);glLoadIdentity();gluLookAt(0,0,3,0,0,0,0,1,0);
  GLUquadric *q=gluNewQuadric();
  if (!q) return failures|4;
  gluQuadricCallback(q,GLU_ERROR,(void(W32API *)(void))error);
  glViewport(0,0,32,32);glDisable(GL_TEXTURE_2D);glDisable(GL_DEPTH_TEST);
  glDisable(GL_FOG);glDisable(GL_BLEND);glDisable(GL_ALPHA_TEST);
  glDisable(GL_SCISSOR_TEST);glDisable(GL_CULL_FACE);glDisable(GL_LIGHTING);
  glClearColor(0,0,0,1);glClear(GL_COLOR_BUFFER_BIT);
  glColor3f(1,0,0);gluSphere(q,0.7,12,8);
  glColor3f(0,1,0);gluCylinder(q,0.2,0.1,0.8,12,2);
  gluDisk(q,0.1,0.3,12,2);gluPartialDisk(q,0.1,0.4,12,2,0,90);
  gluDeleteQuadric(q);
  GLUtesselator *t=gluNewTess();
  if (!t) return failures|8;
  gluTessCallback(t,GLU_TESS_BEGIN,(void(W32API *)(void))begin);
  gluTessCallback(t,GLU_TESS_VERTEX,(void(W32API *)(void))vertex);
  gluTessCallback(t,GLU_TESS_END,end);
  gluTessCallback(t,GLU_TESS_ERROR,(void(W32API *)(void))error);
  GLdouble poly[5][3]={{-1,-1,0},{1,-1,0},{1,1,0},{0,0,0},{-1,1,0}};
  vertices=errors=0;
  gluTessBeginPolygon(t,0);gluTessBeginContour(t);
  for(unsigned i=0;i<5;i++) gluTessVertex(t,poly[i],poly[i]);
  gluTessEndContour(t);gluTessEndPolygon(t);gluDeleteTess(t);
  if(vertices<5 || errors) failures|=16;
  unsigned char image[32*32*3];
  glPixelStorei(GL_PACK_ALIGNMENT,1);
  glReadPixels(0,0,32,32,GL_RGB,GL_UNSIGNED_BYTE,image);
  *coverage=0;
  *checksum=2166136261u;
  for(unsigned i=0;i<sizeof(image);i++) {
    if(image[i]) (*coverage)++;
    *checksum=(*checksum^image[i])*16777619u;
  }
  if(!*coverage)failures|=32;
  GLuint texture;glGenTextures(1,&texture);glBindTexture(GL_TEXTURE_2D,texture);
  /* RGB 3x2 with default four-byte aligned rows. */
  unsigned char tex[24]={255,0,0,255,0,0,255,0,0,0,0,0,255,0,0,255,0,0,255,0,0,0,0,0};
  glPixelStorei(GL_UNPACK_ALIGNMENT,4);
  if(gluBuild2DMipmaps(GL_TEXTURE_2D,3,3,2,GL_RGB,GL_UNSIGNED_BYTE,tex)) failures|=64;
  GLint width=0;glGetTexLevelParameteriv(GL_TEXTURE_2D,2,GL_TEXTURE_WIDTH,&width);
  if(width!=1)failures|=128;
  glDeleteTextures(1,&texture);
  if(glGetError()!=GL_NO_ERROR)failures|=256;
  return failures;
}
