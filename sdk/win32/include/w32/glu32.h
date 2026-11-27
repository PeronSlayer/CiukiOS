/* GLU32 bounded utility subset. Constants/prototypes adapted from Wine 10.0's
 * public-domain mingw-w64 glu.h; algorithms: ../glu32/LICENSE-SGI-B-2.0.txt.
 * NURBS is unavailable; see docs/design/win32-glu.md. */
#ifndef W32_GLU32_H
#define W32_GLU32_H
#include <w32/base.h>
#include <w32/gl_types.h>
typedef struct GLUquadric GLUquadric;
typedef struct GLUtesselator GLUtesselator;
#define GLU_INVALID_ENUM 100900
#define GLU_INVALID_VALUE 100901
#define GLU_OUT_OF_MEMORY 100902
#define GLU_INCOMPATIBLE_GL_VERSION 100903
#define GLU_VERSION 100800
#define GLU_EXTENSIONS 100801
#define GLU_TRUE GL_TRUE
#define GLU_FALSE GL_FALSE
#define GLU_SMOOTH 100000
#define GLU_FLAT 100001
#define GLU_NONE 100002
#define GLU_POINT 100010
#define GLU_LINE 100011
#define GLU_FILL 100012
#define GLU_SILHOUETTE 100013
#define GLU_OUTSIDE 100020
#define GLU_INSIDE 100021
#define GLU_TESS_MAX_COORD 1.0e150
#define GLU_TESS_WINDING_RULE 100140
#define GLU_TESS_BOUNDARY_ONLY 100141
#define GLU_TESS_TOLERANCE 100142
#define GLU_TESS_WINDING_ODD 100130
#define GLU_TESS_WINDING_NONZERO 100131
#define GLU_TESS_WINDING_POSITIVE 100132
#define GLU_TESS_WINDING_NEGATIVE 100133
#define GLU_TESS_WINDING_ABS_GEQ_TWO 100134
#define GLU_TESS_BEGIN 100100
#define GLU_TESS_VERTEX 100101
#define GLU_TESS_END 100102
#define GLU_TESS_ERROR 100103
#define GLU_TESS_EDGE_FLAG 100104
#define GLU_TESS_COMBINE 100105
#define GLU_TESS_BEGIN_DATA 100106
#define GLU_TESS_VERTEX_DATA 100107
#define GLU_TESS_END_DATA 100108
#define GLU_TESS_ERROR_DATA 100109
#define GLU_TESS_EDGE_FLAG_DATA 100110
#define GLU_TESS_COMBINE_DATA 100111
#define GLU_TESS_ERROR1 100151
#define GLU_TESS_ERROR2 100152
#define GLU_TESS_ERROR3 100153
#define GLU_TESS_ERROR4 100154
#define GLU_TESS_ERROR5 100155
#define GLU_TESS_ERROR6 100156
#define GLU_TESS_ERROR7 100157
#define GLU_TESS_ERROR8 100158
#define GLU_TESS_MISSING_BEGIN_POLYGON GLU_TESS_ERROR1
#define GLU_TESS_MISSING_BEGIN_CONTOUR GLU_TESS_ERROR2
#define GLU_TESS_MISSING_END_POLYGON GLU_TESS_ERROR3
#define GLU_TESS_MISSING_END_CONTOUR GLU_TESS_ERROR4
#define GLU_TESS_COORD_TOO_LARGE GLU_TESS_ERROR5
#define GLU_TESS_NEED_COMBINE_CALLBACK GLU_TESS_ERROR6
#define GLU_DISPLAY_MODE 100204
#define GLU_U_STEP 100206
#define GLU_V_STEP 100207
#define GLU_OUTLINE_POLYGON 100240
#define GLU_OUTLINE_PATCH 100241
#define GLU_CW 100120
#define GLU_CCW 100121
#define GLU_INTERIOR 100122
#define GLU_EXTERIOR 100123
#define GLU_UNKNOWN 100124
#define GLU_BEGIN GLU_TESS_BEGIN
#define GLU_VERTEX GLU_TESS_VERTEX
#define GLU_END GLU_TESS_END
#define GLU_ERROR GLU_TESS_ERROR
#define GLU_EDGE_FLAG GLU_TESS_EDGE_FLAG
const GLubyte *W32API gluErrorString(GLenum errCode);
const WCHAR   *W32API gluErrorUnicodeStringEXT(GLenum errCode);
const GLubyte *W32API gluGetString(GLenum name);
void W32API gluOrtho2D(GLdouble left,GLdouble right,GLdouble bottom,GLdouble top);
void W32API gluPerspective(GLdouble fovy,GLdouble aspect,GLdouble zNear,GLdouble zFar);
void W32API gluPickMatrix(GLdouble x,GLdouble y,GLdouble width,GLdouble height,GLint viewport[4]);
void W32API gluLookAt(GLdouble eyex,GLdouble eyey,GLdouble eyez,GLdouble centerx,GLdouble centery,GLdouble centerz,GLdouble upx,GLdouble upy,GLdouble upz);
int W32API gluProject(GLdouble objx,GLdouble objy,GLdouble objz,const GLdouble modelMatrix[16],const GLdouble projMatrix[16],const GLint viewport[4],GLdouble *winx,GLdouble *winy,GLdouble *winz);
int W32API gluUnProject(GLdouble winx,GLdouble winy,GLdouble winz,const GLdouble modelMatrix[16],const GLdouble projMatrix[16],const GLint viewport[4],GLdouble *objx,GLdouble *objy,GLdouble *objz);
int W32API gluScaleImage(GLenum format,GLint widthin,GLint heightin,GLenum typein,const void *datain,GLint widthout,GLint heightout,GLenum typeout,void *dataout);
int W32API gluBuild1DMipmaps(GLenum target,GLint components,GLint width,GLenum format,GLenum type,const void *data);
int W32API gluBuild2DMipmaps(GLenum target,GLint components,GLint width,GLint height,GLenum format,GLenum type,const void *data);
GLUquadric *W32API gluNewQuadric(void);
void W32API gluDeleteQuadric(GLUquadric *state);
void W32API gluQuadricNormals(GLUquadric *quadObject,GLenum normals);
void W32API gluQuadricTexture(GLUquadric *quadObject,GLboolean textureCoords);
void W32API gluQuadricOrientation(GLUquadric *quadObject,GLenum orientation);
void W32API gluQuadricDrawStyle(GLUquadric *quadObject,GLenum drawStyle);
void W32API gluCylinder(GLUquadric *qobj,GLdouble baseRadius,GLdouble topRadius,GLdouble height,GLint slices,GLint stacks);
void W32API gluDisk(GLUquadric *qobj,GLdouble innerRadius,GLdouble outerRadius,GLint slices,GLint loops);
void W32API gluPartialDisk(GLUquadric *qobj,GLdouble innerRadius,GLdouble outerRadius,GLint slices,GLint loops,GLdouble startAngle,GLdouble sweepAngle);
void W32API gluSphere(GLUquadric *qobj,GLdouble radius,GLint slices,GLint stacks);
GLUtesselator *W32API gluNewTess(void);
void W32API gluDeleteTess(GLUtesselator *tess);
void W32API gluTessBeginPolygon(GLUtesselator *tess,void *polygon_data);
void W32API gluTessBeginContour(GLUtesselator *tess);
void W32API gluTessVertex(GLUtesselator *tess,GLdouble coords[3],void *data);
void W32API gluTessEndContour(GLUtesselator *tess);
void W32API gluTessEndPolygon(GLUtesselator *tess);
void W32API gluTessProperty(GLUtesselator *tess,GLenum which,GLdouble value);
void W32API gluTessNormal(GLUtesselator *tess,GLdouble x,GLdouble y,GLdouble z);
void W32API gluGetTessProperty(GLUtesselator *tess,GLenum which,GLdouble *value);
void W32API gluQuadricCallback(GLUquadric *qobj,GLenum which,void (W32API *fn)(void));
void W32API gluTessCallback(GLUtesselator *tess,GLenum which,void (W32API *fn)(void));
void W32API gluBeginPolygon(GLUtesselator *tess);
void W32API gluNextContour(GLUtesselator *tess,GLenum type);
void W32API gluEndPolygon(GLUtesselator *tess);
void W32API gluBeginPolygon(GLUtesselator *tess);
void W32API gluEndPolygon(GLUtesselator *tess);
void W32API gluNextContour(GLUtesselator *tess, GLenum type);
GLboolean W32API gluCheckExtension(const GLubyte *name, const GLubyte *extensions);
#endif
