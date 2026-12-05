/* setup_host_stubs.c - empty stand-ins for the game functions FlyCam and Level Select call
 * directly, so the setup host links. The setup host is the download build: it ships without
 * the game's code and generates it from the player's disc, then rebuilds. The game never
 * runs in it. CMakeLists.txt compiles this file only when there is no generated game code,
 * so every other build links the real functions. */
#include "cpu_state.h"

void func_80038D60(CPUState *cpu) { (void)cpu; }   /* FlyCam enter */
void func_80038E5C(CPUState *cpu) { (void)cpu; }   /* FlyCam exit */
void func_8005955C(CPUState *cpu) { (void)cpu; }   /* set the game state */
void func_8002CE34(CPUState *cpu) { (void)cpu; }   /* after FlyCam enter or exit */
void func_8001D418(CPUState *cpu) { (void)cpu; }   /* request a level exit */
