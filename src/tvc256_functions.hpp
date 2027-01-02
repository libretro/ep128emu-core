// Derived from Sandor Vass TVC256++ firmware (MIT, LICENSE.tvc256),
// adapted by Zoltan Balogh and selectively integrated here.
#ifndef EP128EMU_TVC256_FUNCTIONS_HPP
#define EP128EMU_TVC256_FUNCTIONS_HPP
#include <cstddef>
#include <cstdint>
namespace TVC64 { class Memory;
struct TVC256FunctionState { uint8_t textX=0,textY=0,textColor=15,pen=0; };
bool tvc256FunctionSupported(uint8_t code);
size_t tvc256ParameterSize(uint8_t,const uint8_t*,size_t);
uint8_t tvc256Function(Memory&,const uint8_t*,TVC256FunctionState&,uint8_t,uint8_t*,size_t);
}
#endif
