// Compile-fail check: a BodyID is not a TransformID. Nothing here runs; the compiler is the test.
//
// From the repository root, in Git Bash:
//   gcc -std=c11 -Wall -Wextra -fsyntax-only -Iinclude -Iinclude/GL -Iinclude/SDL3 testbed/src/id_type_mismatch.c
//       must compile with no output (the correct calls).
//   gcc -std=c11 -fsyntax-only -DWRONG_ID_TYPE -Iinclude -Iinclude/GL -Iinclude/SDL3 testbed/src/id_type_mismatch.c
//       must FAIL: a BodyID passed where a TransformID is expected.
//   gcc -std=c11 -fsyntax-only -DWRONG_COMPARE -Iinclude -Iinclude/GL -Iinclude/SDL3 testbed/src/id_type_mismatch.c
//       must FAIL: C has no == for ids, use bodyIDEqual().
// The C++ twin is id_type_mismatch.cpp.

#include <druid.h>

void correctCalls(TransformID transform, RenderID render, BodyID body, BodyID other)
{
    Vec3 position = transformGetPosition(transform);
    Vec3 velocity = bodyGetVelocity(body);
    RenderID drawn = renderableCreate(transform, 0);
    b8 same = bodyIDEqual(body, other) || bodyIDIsInvalid(body) || transformIDIsInvalid(transform)
           || renderableIDIsInvalid(render) || renderableIDIsInvalid(drawn);
    (void)position;
    (void)velocity;
    (void)same;
}

#ifdef WRONG_ID_TYPE
void wrongType(BodyID body)
{
    transformGetPosition(body);     // error: a BodyID is not a TransformID
}
#endif

#ifdef WRONG_COMPARE
b8 wrongCompare(BodyID a, BodyID b)
{
    return a == b;                  // error: invalid operands to binary ==
}
#endif
