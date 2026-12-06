#ifndef MYFTP_H
#define MYFTP_H

#define PORT_NUMBER 49999
#define DEBUG_RUN(m, func, ...) do { if(m) {func(__VA_ARGS__);} } while(0)
#define DEBUG(m, format,  ...) do { if(m) { printf("DEBUG: " format "\n" __VA_OPT__(,) __VA_ARGS__); }} while(0)
#define STRINGIFY_IMPL(x) #x
#define STRINGIFY(x) STRINGIFY_IMPL(x) // indirection needed here for macro expansion

#define CHECK_EXIT(func, ...) do { if(func(__VA_ARGS__) == -1) { warn(#func); _exit(1); }} while(0)


#endif
