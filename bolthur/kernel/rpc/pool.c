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

#include "../entry.h"
#include "../lib/string.h"
#include "../lib/assert.h"
#include "../mm/phys.h"
#include "../mm/virt.h"
#include "pool.h"

/**
 * @brief pool start
 */
static uintptr_t rpc_pool_start;

/**
 * @brief current pool size
 */
static uintptr_t rpc_pool_size;

/**
 * @brief backup list head
 */
static rpc_backup_t* head;

/**
 * @brief backup list tail
 */
static rpc_backup_t* tail;

/**
 * @fn void rpc_pool_setup( void )
 * @brief Prepare rpc pool
 */
void rpc_pool_setup( void ) {
  // rpc pool starts with one page => 32 possible rpc
  rpc_pool_start = KERNEL_RPC_POOL_START;
  rpc_pool_size = PAGE_SIZE;
  // map rpc pool
  for ( uintptr_t addr = rpc_pool_start; addr < rpc_pool_start + rpc_pool_size; addr += PAGE_SIZE ) {
    assert( virt_map_address_random(
      virt_current_kernel_context,
      addr,
      VIRT_MEMORY_TYPE_NORMAL,
      VIRT_PAGE_TYPE_READ | VIRT_PAGE_TYPE_WRITE
    ) );
  }
  // setup head and tail
  head = tail = nullptr;
  // init pool
  rpc_pool_init();
}

/**
 * @fn rpc_backup_t* rpc_pool_pop( void )
 * @brief Pop rpc from pool
 * @return
 */
rpc_backup_t* rpc_pool_pop( void ) {
  // try to expand
  if ( ! head && ! rpc_pool_expand() ) {
    return nullptr;
  }
  rpc_backup_t* backup = head;
  // take last element in list
  if ( head == tail ) {
    head = tail = backup->next = nullptr;
    return backup;
  }
  // push head to next
  head = head->next;
  backup->next = nullptr;
  // return backup
  return backup;
}

/**
 * @fn void rpc_pool_push( rpc_backup_t* backup )
 * @brief Push rpc back to pool
 * @param backup
 */
void rpc_pool_push( rpc_backup_t* backup ) {
  backup->next = nullptr;
  if ( ! head ) {
    head = tail = backup;
    return;
  }
  tail->next = backup;
  tail = backup;
}

/**
 * @fn void rpc_pool_init( void )
 * @brief Init rpc pool
 */
void rpc_pool_init( void ) {
  _Static_assert( 128 == sizeof( rpc_backup_t ), "rpc_backup_t must be exactly 128 bytes" );
  for (
    uintptr_t addr = rpc_pool_start;
    addr < rpc_pool_start + rpc_pool_size;
    addr += sizeof( rpc_backup_t )
  ) {
    // clear out backup structure
    memset( ( void* )addr, 0, sizeof( rpc_backup_t ) );
    // push it
    rpc_pool_push( ( rpc_backup_t* )addr );
  }
}

/**
 * @fn void rpc_pool_expand( void )
 * @brief Expand rpc pool
 */
bool rpc_pool_expand( void ) {
  const uintptr_t new_size = rpc_pool_size + PAGE_SIZE;
  // handle limit reached
  if ( rpc_pool_start + new_size > KERNEL_RPC_POOL_END ) {
    return false;
  }
  // try map it
  if ( ! virt_map_address_random(
      virt_current_kernel_context,
      rpc_pool_start + rpc_pool_size,
      VIRT_MEMORY_TYPE_NORMAL,
      VIRT_PAGE_TYPE_READ | VIRT_PAGE_TYPE_WRITE
  ) ) {
    return false;
  }
  // setup
  for (
    uintptr_t addr = rpc_pool_start + rpc_pool_size;
    addr < rpc_pool_start + new_size;
    addr += sizeof( rpc_backup_t )
  ) {
    // clear out backup structure
    memset( ( void* )addr, 0, sizeof( rpc_backup_t ) );
    // push it
    rpc_pool_push( ( rpc_backup_t* )addr );
  }
  // finally set new size
  rpc_pool_size = new_size;
  // return success
  return true;
}
