# Druid 1.0 plan

Decided 2026-10-19. Read this at the start of a class session, then pick up at the
first unticked step in "Build order". Branch `Druid 1.0` only when the cube template
runs and the pool game runs on the new ECS.

## Where things sit

- Druid stays the engine and stays **pure C**. A **C++ layer is optional sugar**:
  operators on maths types, a typed `Soa<T>` whose layout comes from C++26 reflection,
  and the ImGui editor. The C side never includes a C++ header. Calls go down, never up.
- The **C core owns entity storage** as type-erased columns described by a layout table.
  A C game writes that table with an `offsetof` macro. A C++ game gets it from reflection.
- Storage model: **archetypes**. (Most machinery of the three options. Build the type
  registry and layout table first; both models need those, so the choice can still move.)
- Toolchain: **CMake, GCC 16 (MSYS2 ucrt64) primary**, Clang as a check. Reflection is
  `-std=c++26 -freflection`. MSVC is not a target.
- Hot reload: engine owns all state, game DLL has no statics, exposes `init/update/render/exit`
  as `extern "C"`, gets a context pointer every call, `onReload` re-fetches pointers.
- First-hour experience: **empty template project with a cube**. Pool game is a showcase.
- Reuse from druid: port subsystems one by one (render, importer, framebuffer, audio).
  Entity layer is rewritten.
- Teaching: I write first, Claude explains what went wrong, points at sources, quizzes me.
  Claude does not write the SoA, World, wrapper or inspector code.
- Pace: a few hours a week in class. Every step must finish in one sitting.

## Build order

- [ ] 1. **Layout table in C.** `FieldDesc { size, align, offset }`,
      `ComponentLayout { fields, count, stride }`, `FIELD(T, member)` macro.
      One component, one test that prints the table.
- [ ] 2. **Type-erased columns in C.** `columnsCreate(arena, layout, capacity)`, push,
      remove by swap, pointer to field N of row M. No entities yet.
- [ ] 3. **Reflection in C++.** `layoutOf<T>()` builds the same `ComponentLayout` from
      `nonstatic_data_members_of`. Test it equals the macro's table for the same struct.
      Once this passes, the C side never needs to know reflection exists.
- [ ] 4. **Entity records and one archetype.** Entity = index + generation. One archetype,
      one component. Create, destroy, iterate.
- [ ] 5. **Archetype moves.** Adding a component moves a row to another archetype.
      The edge cache between archetypes.
- [ ] 6. **Queries.** Match archetypes by component set, hand systems typed column
      pointers per matching archetype.
- [ ] 7. **Cube template project.**
- [ ] 8. **Editor inspector from reflection.** One widget per member type.
- [ ] 9. **Pool game on the new ECS.** Then branch `Druid 1.0`.

## Sources, before step 1 and step 4

- Mike Acton, "Data-Oriented Design and C++", CppCon 2014. The framing.
- Sander Mertens, flecs blog, "Building an ECS" series. Clearest archetype walkthrough;
  flecs is C so the shapes map directly.
- Andrew Kelley, "Practical Data-Oriented Design", Handmade Seattle 2021. Layouts.
- Our Machinery dev blog (archived on the Wayback Machine). C engine, hot reload, plugins.
- P2996 (C++26 reflection) and Barry Revzin's blog posts on it for readable examples.

## First quiz (after the flecs posts)

Without looking: an entity with Transform and RigidBody gains a Collider. What happens
in memory? Where did its old row go, what filled the gap, and what has to be updated so
a handle to it still works? Answer this before starting step 5.

## Why

Druid got to a state I no longer understood well enough to make games with or explain
to others. The new version has to be smaller, with one obvious way to do each thing,
and I have to be able to read and write every part of it without help.

## Lab notes from the 8Ball C++ repo

Things reached for in C++ that earned their place, to be mirrored in the wrapper:
- operator overloading on Vec2/Vec3/Mat4
- typed storage via templates
- `std::string` / `std::vector` only at the edges (loading, resource tables)
(add to this list as the pool game grows)
