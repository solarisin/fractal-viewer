#pragma once

#include <glad/gl.h>

#include <initializer_list>
#include <string>

namespace fv::gl {

// Returns 0 and fills `log` on failure.
GLuint compileShader(GLenum type, const std::string& source, std::string& log);
GLuint linkProgram(std::initializer_list<GLuint> shaders, std::string& log);

} // namespace fv::gl
