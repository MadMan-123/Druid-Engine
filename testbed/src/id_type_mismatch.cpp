// Compile-fail check, C++ twin of id_type_mismatch.c: a BodyID is not a TransformID, but ids
// do compare with == and != through druid.hpp. Nothing here runs; the compiler is the test.
//
// From the repository root, in Git Bash (no reflection flag needed):
//   g++ -std=c++17 -Wall -Wextra -fsyntax-only -Iinclude -Iinclude/GL -Iinclude/SDL3 testbed/src/id_type_mismatch.cpp
//       must compile with no output (the correct calls, == and != on ids, the druid:: overloads).
//   g++ -std=c++17 -fsyntax-only -DWRONG_ID_TYPE -Iinclude -Iinclude/GL -Iinclude/SDL3 testbed/src/id_type_mismatch.cpp
//       must FAIL: a BodyID passed where a TransformID is expected.
//   g++ -std=c++17 -fsyntax-only -DWRONG_COMPARE -Iinclude -Iinclude/GL -Iinclude/SDL3 testbed/src/id_type_mismatch.cpp
//       must FAIL: a BodyID compared with a TransformID.
//   The same three lines with clang++ should give the same result.

#include <druid.hpp>

bool correctCalls(TransformID transform, RenderID render, BodyID body, BodyID other)
{
    Vec3 position = transformGetPosition(transform);
    Vec3 velocity = druid::velocity(body);
    druid::setPosition(transform, position);
    bool ok = druid::valid(transform) && druid::valid(render) && druid::valid(body);
    return ok && body != other && render != RENDER_INVALID && transform == transform
        && velocity.y == 0.0f;
}

#ifdef WRONG_ID_TYPE
void wrongType(BodyID body)
{
    transformGetPosition(body);     // error: cannot convert BodyID to TransformID
}
#endif

#ifdef WRONG_COMPARE
bool wrongCompare(BodyID body, TransformID transform)
{
    return body == transform;       // error: no match for operator==
}
#endif
