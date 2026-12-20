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
#include "../cpu.h"
#include "../../../../mm/virt.h"
#include "../../../../rpc/generic.h"
#include "../../cache.h"
#include "../../../../cache.h"
#include "../../../../syscall.h"
#include "../../../../timer.h"
#include "../../../../rpc/backup.h"
#include "../../../../lib/assert.h"
#include "../../../../task/queue.h"
#if defined( PRINT_RPC )
  #include "../../../../debug/debug.h"
#endif

/**
 * @fn bool rpc_restore_thread(task_thread_t*)
 * @brief Try thread restore
 * @param thread
 * @return
 */
bool rpc_generic_restore( task_thread_t* thread ) {
  // ensure proper state
  if ( TASK_THREAD_STATE_RPC_ACTIVE != thread->state ) {
    return false;
  }
  // variables
  rpc_backup_t* backup = thread->current_active_backup;
  // handle nothing to restore
  if ( ! backup ) {
    // return error
    return false;
  }
  // restore cpu registers
  memcpy(
    thread->current_context,
    backup->context,
    sizeof( cpu_register_context_t )
  );
  // handle current thread
  if ( backup->thread == task_thread_current_thread ) {
    // invalidate instruction cache
    cache_invalidate_instruction_cache();
    // flush branch target
    cache_flush_branch_target();
  }
  // set correct state
  task_thread_set_state( thread, backup->thread_state );
  // restore thread state data
  thread->state_data.data_size = backup->thread_state_data.data_size;
  // reset active rpc
  thread->current_active_backup = nullptr;
  // reset interrupt handling flag
  if ( backup->is_interrupt && backup->thread->handling_interrupt ) {
    backup->thread->handling_interrupt = false;
  }
  // enqueue to blocked if not active or rpc is queued ( nested )
  if ( ! task_thread_is_active( thread ) ) {
    task_queue_enqueue_blocked( thread );
  }
  // handle sync return on end
  if ( backup->sync_return_on_end ) {
    // populate return for sync request ( rpc raise is waiting at source )
    syscall_populate_success64( thread->current_context, backup->sync_return_data_id );
    // unblock if necessary
    task_unblock_threads(
      thread->process,
      TASK_THREAD_STATE_RPC_WAIT_FOR_RETURN,
      ( task_state_data_t ){ .data_size = backup->sync_return_blocked_data_id }
    );
  }
  // finally remove found entry
  assert( list_remove_item( thread->process->rpc_queue, backup->list_item, true ) );
  // initialize next backup
  rpc_backup_t* next = nullptr;
  // first try to finish already prepared or interrupt rpc
  for ( auto item = thread->process->rpc_queue->first; item != nullptr; item = item->next ) {
    auto const tmp = ( rpc_backup_t* )( ( uintptr_t )item->data );
    if ( ! tmp->active && tmp->thread == thread && ( tmp->prepared || tmp->is_interrupt ) ) {
      next = tmp;
      break;
    }
  }
  // in case next is not set continue with normal rpc
  if ( ! next ) {
    for ( auto item = thread->process->rpc_queue->first; item != nullptr; item = item->next ) {
      auto const tmp = ( rpc_backup_t* )( ( uintptr_t )item->data );
      if ( ! tmp->active && tmp->thread == thread ) {
        next = tmp;
        break;
      }
    }
  }
  // handle next
  if ( next ) {
    // return prepared invoke
    return rpc_generic_prepare_invoke( next, nullptr );
  }
  // return success
  return true;
}

/**
 * @fn bool rpc_generic_prepare_invoke(rpc_backup_t*, const void*)
 * @brief Prepare rpc invoke with backup data
 * @param backup
 * @param context
 * @return
 */
bool rpc_generic_prepare_invoke( rpc_backup_t* backup, const void* context ) {
  // debug output
  #if defined( PRINT_RPC )
    DEBUG_OUTPUT( "rpc_generic_prepare_invoke( %p )!\r\n", backup )
  #endif
  // cache thread and process
  task_thread_t* const thread = backup->thread;
  auto const proc = thread->process;
  // handle already prepared
  if ( backup->prepared ) {
    // debug output
    #if defined( PRINT_RPC )
      DEBUG_OUTPUT( "everything already prepared!\r\n" )
    #endif
    // set to active since it might have been deactivated beforehand
    backup->active = true;
    // set current active backup pointer
    thread->current_active_backup = backup;
    // set handling interrupt flag if interrupt
    thread->handling_interrupt = backup->is_interrupt;
    // reset thread state if thread is active and it was pushed to queued
    if ( thread == task_thread_current_thread ) {
      // set to active if state is queued
      if ( TASK_THREAD_STATE_RPC_QUEUED == backup->thread->state ) {
        // set active state
        task_thread_set_state( thread, TASK_THREAD_STATE_RPC_ACTIVE );
        // dequeue blocked
        task_queue_dequeue_blocked( thread );
      }
      // invalidate instruction cache
      cache_invalidate_instruction_cache();
      // flush branch target
      cache_flush_branch_target();
    }
    // return success
    return true;
  }
  // evaluate wait for return block
  bool wait_for_return_block = false;
  if ( TASK_THREAD_STATE_RPC_WAIT_FOR_RETURN == backup->thread->state ) {
    const rpc_origin_source_t* rpc_backup = nullptr;
    if ( backup->origin_data_id && ! backup->is_timer && ! backup->is_interrupt ) {
      rpc_backup = rpc_generic_source_info( backup->origin_data_id );
      while ( rpc_backup && rpc_backup->origin_rpc_id ) {
        rpc_backup = rpc_generic_source_info( rpc_backup->origin_rpc_id );
      }
    }
    // wait for return is blocked when it's an interrupt, has no rpc backup (
    // fired directly asynchronous ) or when pid is not backup source process (
    // nested are only allowed within themselves )
    wait_for_return_block = backup->is_interrupt
      || backup->is_timer
      || ! rpc_backup
      || backup->thread->process->id != rpc_backup->source_process;
    // when an interrupt is running, block it
    if ( backup->thread->handling_interrupt && ! wait_for_return_block ) {
      wait_for_return_block = true;
    }
  }
  // enqueue only when rpc is queued / active or wait for return is blocked
  // and backup is not an interrupt
  if (
    (
      TASK_THREAD_STATE_RPC_QUEUED == backup->thread->state
      || TASK_THREAD_STATE_RPC_ACTIVE == backup->thread->state
      || wait_for_return_block
    ) && ! backup->is_interrupt
  ) {
    // return success
    return true;
  }
  // handle origin is kernel and thread is currently active. This can happen
  // when thread is calling e.g. finish svc and a fast interrupt occurs
  if (
    EVENT_ORIGIN_KERNEL == event_determine_origin( context )
    && thread == task_thread_current_thread
  ) {
    // handle active backup
    if ( thread->current_active_backup ) {
      // get current active rpc
      const rpc_backup_t* active = thread->current_active_backup;
      assert( active && active != backup );
      // remove current backup from list without cleanup
      if ( ! list_remove_item( thread->process->rpc_queue, backup->list_item, false ) ) {
        // debug output
        #if defined( PRINT_RPC )
          DEBUG_OUTPUT( "Unable to remove active from list without cleanup\r\n" )
        #endif
        // return error
        return false;
      }
      // insert before active item
      backup->list_item = list_insert_item_after( thread->process->rpc_queue,
        active->list_item, backup->list_item );
      // check for error
      if ( ! backup->list_item ) {
        // debug output
        #if defined( PRINT_RPC )
          DEBUG_OUTPUT( "Unable to insert backup after active\r\n" )
        #endif
        // return error
        return false;
      }
    }
    // return success
    return true;
  }
  // handle nested rpc
  if ( backup->thread->current_active_backup ) {
    // get current active rpc
    rpc_backup_t* active = backup->thread->current_active_backup;
    assert( active && active != backup );
    // remove current backup from list without cleanup
    if ( ! list_remove_item( backup->thread->process->rpc_queue, backup->list_item, false ) ) {
      // debug output
      #if defined( PRINT_RPC )
        DEBUG_OUTPUT( "Unable to remove active from list without cleanup\r\n" )
      #endif
      // return error
      return false;
    }
    // insert before active item
    backup->list_item = list_insert_item_before( backup->thread->process->rpc_queue,
      active->list_item, backup->list_item );
    // check for error
    if ( ! backup->list_item ) {
      // debug output
      #if defined( PRINT_RPC )
        DEBUG_OUTPUT( "Unable to insert backup before active\r\n" )
      #endif
      // return error
      return false;
    }
    // set currently active rpc to inactive
    active->active = false;
  }
  // cache state and evaluate necessary unblock
  const task_thread_state_t prev_state = thread->state;
  const bool unblock_thread = TASK_THREAD_STATE_RPC_WAIT_FOR_CALL == prev_state
    || TASK_THREAD_STATE_RPC_WAIT_FOR_RETURN == prev_state;
  // copy over content, state and state data
  memcpy( backup->context, thread->current_context, sizeof( cpu_register_context_t ) );
  backup->thread_state = prev_state;
  backup->thread_state_data.data_size = thread->state_data.data_size;
  // set thread state backup to active in case it's wait for call or state ready
  if (
    TASK_THREAD_STATE_RPC_WAIT_FOR_CALL == backup->thread_state
    || TASK_THREAD_STATE_READY == backup->thread_state
  ) {
    backup->thread_state = TASK_THREAD_STATE_ACTIVE;
  }
  // determine target state for execution
  if ( thread->current_active_backup ) {
    // case squeezed in due to interrupt
    backup->state_to_use = ( TASK_THREAD_STATE_RPC_WAIT_FOR_RETURN == prev_state )
      ? TASK_THREAD_STATE_RPC_QUEUED
      : prev_state;
  } else {
    // not squeezed in
    backup->state_to_use = TASK_THREAD_STATE_RPC_QUEUED;
  }
  // handle interruptable sleep timer
  if (
    thread->interruptable_sleep_timer
    && ! thread->interruptable_sleep_timer->handled
  ) {
    // mark as handled
    thread->interruptable_sleep_timer->handled = true;
    // look for oldest backup in this thread
    rpc_backup_t* root_backup = backup;
    for ( auto item = proc->rpc_queue->last; item != nullptr; item = item->previous ) {
      auto const tmp = ( rpc_backup_t* )( ( uintptr_t )item->data );
      if ( tmp->thread == thread && tmp->prepared ) {
        root_backup = tmp;
        break;
      }
    }
    // set thread state to active
    root_backup->thread_state = TASK_THREAD_STATE_ACTIVE;
  }
  // setup user space register
  cpu_register_context_t* cpu = thread->current_context;
  const uintptr_t sp = cpu->reg.sp;
  const uint32_t fpscr = cpu->reg.fpscr;
  cpu->reg.pc = proc->rpc_handler & ~1U;
  cpu->reg.lr = 0;
  cpu->reg.sp = sp & ~0xFU;
  cpu->reg.fpscr = fpscr;
  cpu->reg.spsr = CPSR_MODE_USER;
  if ( ( uint32_t )proc->rpc_handler & 0x1U ) {
    cpu->reg.spsr |= CPSR_THUMB;
  }
  // handle interrupt
  if ( backup->is_interrupt ) {
    cpu->reg.spsr |= ( CPSR_FIQ_INHIBIT | CPSR_IRQ_INHIBIT | CPSR_ASYNC_ABORT_INHIBIT );
  }
  // populate parameters
  // pass type => 32 bit
  cpu->reg.r0 = backup->type;
  // pass pid => 32 bit
  cpu->reg.r1 = ( backup->source && backup->source->process )
    ? ( size_t )backup->source->process->id
    : 0;
  // pass data id => 64 bit
  cpu->reg.r2 = ( uint32_t )backup->data_id; // lower value
  cpu->reg.r3 = ( uint32_t )( ( backup->data_id >> 32 ) & 0xFFFFFFFFU ); // higher value
  // pass origin data id => 64 bit
  cpu->reg.r4 = ( uint32_t )backup->origin_data_id; // lower value
  cpu->reg.r5 = ( uint32_t )( ( backup->origin_data_id >> 32 ) & 0xFFFFFFFFU ); // higher value
  // switch thread state
  if (
    thread == task_thread_current_thread
    && TASK_THREAD_STATE_RPC_QUEUED == backup->state_to_use
  ) {
    task_thread_set_state( thread, TASK_THREAD_STATE_RPC_ACTIVE );
  } else {
    task_thread_set_state( thread, backup->state_to_use );
  }
  // unblock if necessary
  if ( unblock_thread ) {
    task_queue_dequeue_blocked( thread );
  }
  // set prepared and active
  backup->prepared = true;
  backup->active = true;
  // carry over handling interrupt and set current active backup
  thread->handling_interrupt = backup->is_interrupt;
  thread->current_active_backup = backup;
  // handle current thread
  if ( thread == task_thread_current_thread ) {
    cache_invalidate_instruction_cache();
    cache_flush_branch_target();
  }
  return true;
}
