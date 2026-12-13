#include "render/EmbeddedShaders.h"

#include <stdexcept>
#include <string>

namespace fv::shaders {

std::string_view get(std::string_view path) {
    for (const auto& s : all())
        if (s.path == path) return s.source;
    throw std::runtime_error("missing embedded shader: " + std::string(path));
}

} // namespace fv::shaders
