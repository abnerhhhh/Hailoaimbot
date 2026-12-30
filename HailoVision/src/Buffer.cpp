#include "Detection.hpp"
#include <sys/mman.h>
#include <stdexcept>
namespace hv {
Buffer Buffer::allocate(std::size_t size) {
    if (!size) throw std::invalid_argument("Empty tensor buffer");
    void *p=mmap(nullptr,size,PROT_READ|PROT_WRITE,MAP_PRIVATE|MAP_ANONYMOUS,-1,0);
    if (p==MAP_FAILED) throw std::bad_alloc();
    // mmap rounds the allocation to full pages, including the final output page.
    return {std::shared_ptr<std::uint8_t>(static_cast<std::uint8_t*>(p),[size](void *address){munmap(address,size);}),size};
}
}
