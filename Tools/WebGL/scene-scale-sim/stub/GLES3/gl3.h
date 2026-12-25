#pragma once
typedef struct FenceT* GLsync; typedef int GLint; typedef int GLsizei; typedef unsigned GLenum;
#define GL_UNSIGNALED 0
#define GL_SIGNALED 1
#define GL_SYNC_STATUS 2
#define GL_SYNC_GPU_COMMANDS_COMPLETE 3
GLsync glFenceSync(GLenum, int); void glDeleteSync(GLsync); void glGetSynciv(GLsync, GLenum, GLsizei, GLsizei*, GLint*); inline void glFlush() {}
