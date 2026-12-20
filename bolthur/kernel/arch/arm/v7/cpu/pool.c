/**
 * Copyright (C) 2018 - 2026 bolthur project.
 *
 * This file is part of bolthur/kernel.
 *
 * bolthur/kernel is free software: you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation, either version 3 of the License, or
 * (at your option) any later version.
 *
 * bolthur/kernel is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 * GNU General Public License for more details.
 *
 * You should have received a copy of the GNU General Public License
 * along with bolthur/kernel.  If not, see <http://www.gnu.org/licenses/>.
 */

#include "../../../../lib/string.h"
#include "../../../../lib/assert.h"
#include "../../../../cpu/pool.h"
#include "../../../../entry.h"
#include "../../../../mm/phys.h"
#include "../../../../mm/virt.h"
#include "pool.h"

/**
 * @fn void cpu_pool_push(const void*)
 * @brief Push cpu structure back to pool
 * @param entry
 */
void cpu_pool_push( const void* entry ) {
  auto const container = CPU_POOL_GET_CONTAINER( entry );
  container->next = nullptr;
  if ( ! cpu_pool_head ) {
    cpu_pool_head = cpu_pool_tail = container;
    return;
  }
  cpu_pool_tail->next = container;
  cpu_pool_tail = container;
}

/**
 * @fn void* cpu_pool_pop(void)
 * @brief Pop cpu structure from pool
 * @return
 */
void* cpu_pool_pop( void ) {
  // try to expand if empty
  if ( ! cpu_pool_head && ! cpu_pool_expand() ) {
    return nullptr;
  }
  // next context is taken from head
  cpu_pool_t* cpu = cpu_pool_head;
  // take last element in list
  if ( cpu_pool_head == cpu_pool_tail ) {
    // reset head, tail and next
    cpu_pool_head = cpu_pool_tail = cpu->next = nullptr;
    // return address to context
    return &cpu->context;
  }
  // push head to next
  cpu_pool_head = cpu_pool_head->next;
  // reset next pointer
  cpu->next = nullptr;
  // return cpu context
  return &cpu->context;
}

/**
 * @fn void cpu_pool_init(void)
 * @brief Init cpu pool
 */
void cpu_pool_init( void ) {
  // get max pool count
  const size_t pool_count = cpu_pool_size / CONTEXT_STRIDE;
  // iterate through pool count
  for ( size_t i = 0; i < pool_count; i++ ) {
    // calculate address
    const uintptr_t addr = ( uintptr_t )( ( ( uint8_t* )cpu_pool_start ) + i * CONTEXT_STRIDE );
    // clear out
    memset( ( void* )addr, 0, sizeof( cpu_pool_t ) );
    // get pool
    auto const cpu = ( cpu_pool_t* )addr;
    // push to list
    cpu_pool_push( &cpu->context );
  }
}

/**
 * @fn void cpu_pool_expand(void)
 * @brief Expand cpu pool
 */
bool cpu_pool_expand( void ) {
  // calculate new size
  const uintptr_t new_size = cpu_pool_size + PAGE_SIZE;
  // handle limit reached
  if ( cpu_pool_start + new_size > KERNEL_CPU_POOL_END ) {
    return false;
  }
  // try map it
  if ( ! virt_map_address_random(
      virt_current_kernel_context,
      cpu_pool_start + cpu_pool_size,
      VIRT_MEMORY_TYPE_NORMAL,
      VIRT_PAGE_TYPE_READ | VIRT_PAGE_TYPE_WRITE
  ) ) {
    return false;
  }
  // get max pool count
  constexpr size_t pool_count = PAGE_SIZE / CONTEXT_STRIDE;
  // get max existing index
  const size_t max_existing_index = cpu_pool_size / CONTEXT_STRIDE;
  // iterate through pool count
  for ( size_t i = 0; i < pool_count; i++ ) {
    // calculate address
    const uintptr_t addr = ( uintptr_t )( ( ( uint8_t* )cpu_pool_start ) + ( max_existing_index + i ) * CONTEXT_STRIDE );
    // clear out
    memset( ( void* )addr, 0, sizeof( cpu_pool_t ) );
    // get pool
    auto const cpu = ( cpu_pool_t* )addr;
    // push to list
    cpu_pool_push( &cpu->context );
  }
  // finally set new size
  cpu_pool_size = new_size;
  // return success
  return true;
}
