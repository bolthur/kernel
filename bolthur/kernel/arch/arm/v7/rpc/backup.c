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
#include "../../../../lib/inttypes.h"
#include "../cpu.h"
#include "../../../../mm/virt.h"
#include "../../../../rpc/backup.h"
#include "../../../../cpu/pool.h"
#include "../../../../lib/assert.h"
#include "../../../../rpc/data.h"
#include "../../../../rpc/pool.h"
#if defined( PRINT_RPC )
  #include "../../../../debug/debug.h"
#endif

/**
 * @fn rpc_backup_t* rpc_backup_create(task_thread_t*, const task_process_t*, size_t, const void*, size_t, task_thread_t*, bool, uint64_t, bool, bool, bool, const void*)
 * @brief Helper to create rpc backup
 * @param source
 * @param target
 * @param type
 * @param data
 * @param data_size
 * @param target_thread
 * @param sync
 * @param origin_data_id
 * @param disable_data
 * @param is_interrupt
 * @param is_timer
 * @param context
 * @return
 */
rpc_backup_t* rpc_backup_create(
  task_thread_t* source,
  const task_process_t* target,
  const size_t type,
  const void* data,
  const size_t data_size,
  task_thread_t* target_thread,
  const bool sync,
  const uint64_t origin_data_id,
  const bool disable_data,
  const bool is_interrupt,
  const bool is_timer,
  [[maybe_unused]] const void* context
) {
  // try to use target thread
  task_thread_t* thread = target_thread;
  // choose one from free thread list
  if ( ! thread ) {
    auto current = target->thread_list->first;
    // loop until usable thread has been found
    while ( current && ! thread ) {
      // get thread
      auto const tmp = ( task_thread_t* )( ( uintptr_t )current->data );
      // FIXME: CHECK IF ACTIVE
      thread = tmp;
      // get next thread
      current = current->next;
    }
  }
  // handle no inactive thread
  if ( ! thread ) {
    return nullptr;
  }
  // ensure correct state
  if ( ! thread->process->rpc_ready ) {
    // debug output
    #if defined( PRINT_RPC )
      DEBUG_OUTPUT( "thread not ready %d!\r\n", thread->state )
    #endif
    return nullptr;
  }
  // reserve space for backup object
  rpc_backup_t* backup = rpc_pool_pop();
  if ( ! backup ) {
    #if defined( PRINT_RPC )
      DEBUG_OUTPUT( "Unable to reserve memory for backup structure!\r\n" )
    #endif
    return nullptr;
  }
  // reserve space for backup context
  backup->context = cpu_pool_pop();
  if ( ! backup->context ) {
    rpc_backup_destroy( backup );
    return nullptr;
  }
  // prepare and backup context area
  memset( backup->context, 0, sizeof( cpu_register_context_t ) );
  // backup parameter data as message
  backup->data_id = 0;
  if ( ! disable_data ) {
    // determine payload and payload size
    const void* payload = ( data && data_size ) ? data : "";
    const size_t payload_size = ( data && data_size ) ? data_size : sizeof( char );
    // add to queue
    const int err = rpc_data_queue_add(
      thread->process->id,
      payload,
      payload_size,
      &backup->data_id
    );
    // handle error
    if ( err ) {
      // debug output
      #if defined( PRINT_RPC )
        DEBUG_OUTPUT( "Adding to queue failed with code %d\r\n", err )
      #endif
      rpc_backup_destroy( backup );
      return nullptr;
    }
  }
  // populate remaining values
  backup->thread = thread;
  backup->thread_state = TASK_THREAD_STATE_ACTIVE;
  backup->thread_state_data.data_size = 0;
  backup->prepared = false;
  backup->source = source;
  backup->type = type;
  backup->sync = sync;
  backup->origin_data_id = origin_data_id;
  backup->sync_return_data_id = 0;
  backup->sync_return_blocked_data_id = 0;
  backup->sync_return_on_end = false;
  backup->is_interrupt = is_interrupt;
  backup->is_timer = is_timer;
  backup->state_to_use = TASK_THREAD_STATE_RPC_QUEUED;
  backup->active = false;
  backup->list_item = nullptr;
  // push back backup to queue
  list_item_t* item = list_push_back_data( thread->process->rpc_queue, ( uintptr_t )backup );
  if ( ! item ) {
    rpc_backup_destroy( backup );
    return nullptr;
  }
  // cache in backup
  backup->list_item = item;
  // return created backup
  return backup;
}
