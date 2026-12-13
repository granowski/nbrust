#ifndef INTRINSICS_H
#define INTRINSICS_H

// C helper text emitted once into the generated C file, after the basic typedefs.
// These back the std items that have no Rust-source body (clock, stdin and stdout).
const char *intrinsics_c_helpers(void);

#endif
