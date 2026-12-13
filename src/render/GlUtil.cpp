#include "render/GlUtil.h"

#include <vector>

namespace fv::gl {

GLuint compileShader(GLenum type, const std::string& source, std::string& log) {
    GLuint s = glCreateShader(type);
    const char* src = source.c_str();
    glShaderSource(s, 1, &src, nullptr);
    glCompileShader(s);
    GLint ok = 0;
    glGetShaderiv(s, GL_COMPILE_STATUS, &ok);
    if (!ok) {
        GLint len = 0;
        glGetShaderiv(s, GL_INFO_LOG_LENGTH, &len);
        std::vector<char> buf(static_cast<size_t>(len) + 1);
        glGetShaderInfoLog(s, len, nullptr, buf.data());
        log = buf.data();
        glDeleteShader(s);
        return 0;
    }
    return s;
}

GLuint linkProgram(std::initializer_list<GLuint> shaders, std::string& log) {
    GLuint p = glCreateProgram();
    for (GLuint s : shaders) glAttachShader(p, s);
    glLinkProgram(p);
    for (GLuint s : shaders) {
        glDetachShader(p, s);
        glDeleteShader(s);
    }
    GLint ok = 0;
    glGetProgramiv(p, GL_LINK_STATUS, &ok);
    if (!ok) {
        GLint len = 0;
        glGetProgramiv(p, GL_INFO_LOG_LENGTH, &len);
        std::vector<char> buf(static_cast<size_t>(len) + 1);
        glGetProgramInfoLog(p, len, nullptr, buf.data());
        log = buf.data();
        glDeleteProgram(p);
        return 0;
    }
    return p;
}

} // namespace fv::gl
