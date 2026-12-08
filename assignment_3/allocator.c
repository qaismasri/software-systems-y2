#include <sys/mman.h>
#include "allocator.h"
#include "freelist.h"

void *get_mem_block(void *addr, size_t mem_size)
{
    void *h_ptr = mmap(addr, mem_size, PROT_READ | PROT_WRITE,
                       MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);

    if (h_ptr == MAP_FAILED)
        return NULL;
    return h_ptr;
}

void *smalloc(size_t num_bytes)
{
    if (fl_is_empty()) {
        void *mem = get_mem_block(NULL, MEM_SIZE);
        if (mem == NULL)
            return NULL;
        init_free_list(mem, MEM_SIZE);
    }

    common_header_t *prev;
    common_header_t *block = fl_find_first_fit(num_bytes, &prev);
    if (block == NULL)
        return NULL;

    fl_take(block, prev, num_bytes);
    return (char *)block + sizeof(common_header_t);
}

void sfree(void *mem_ptr)
{
    if (mem_ptr == NULL)
        return;

    common_header_t *header = (common_header_t *)((char *)mem_ptr - sizeof(common_header_t));
    fl_insert_head(header);
}

void allocator_list_dump(void)
{
    fl_dump();
}

size_t allocator_free_mem_size(void)
{
    return fl_free_bytes();
}

size_t allocator_req_mem(size_t num_bytes)
{
    return num_bytes + sizeof(common_header_t);
}
