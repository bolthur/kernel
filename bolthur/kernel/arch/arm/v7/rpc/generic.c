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
#include "../../../../cpu/pool.h"
#include "../../../../rpc/backup.h"
#include "../../../../lib/assert.h"
#include "../../../../task/queue.h"
#if defined( PRINT_RPC )
  #include "../../../../debug/debug.h"
#endif

/**
 * @fn bool rpc_restore_thread(task_thread_t*)
 * @brief Try thread restore
 *
 * @param thread
 * @return
 */
bool rpc_generic_restore( task_thread_t* thread ) {
  // ensure proper states
  if ( TASK_THREAD_STATE_RPC_ACTIVE != thread->state ) {
    #if defined( PRINT_RPC )
      DEBUG_OUTPUT( "Invalid state, expected %d but received %d\r\n",
        TASK_THREAD_STATE_RPC_ACTIVE, thread->state )
    #endif
    return false;
  }
  // variables
  rpc_backup_t* backup = thread->current_active_backup;
  // handle nothing to restore
  if ( ! backup ) {
    // debug output
    #if defined( PRINT_RPC )
      DEBUG_OUTPUT( "No backup found for restore!\r\n" )
    #endif
    // return error
    return false;
  }
  // debug output
  #if defined( PRINT_RPC )
    DEBUG_OUTPUT(
      "backup->thread_state = %d, backup->thread_state_data.data_size = %llu\r\n",
      backup->thread_state,
      backup->thread_state_data.data_size
    )
    DUMP_REGISTER( thread->current_context )
    DEBUG_OUTPUT( "process id = %d\r\n", thread->process->id )
  #endif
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
  // debug output
  #if defined( PRINT_RPC )
    DUMP_REGISTER( thread->current_context )
    DEBUG_OUTPUT( "process id = %d\r\n", thread->process->id )
    DEBUG_OUTPUT( "pid: %d, backup thread state = %d, thread state = %d\r\n",
      backup->thread->process->id, backup->thread->state, backup->thread_state )
  #endif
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
    // debug output
    #if defined( PRINT_RPC )
      DEBUG_OUTPUT(
        "unblock threads of process %d and blocked data %zu\r\n",
        thread->process->id,
        backup->sync_return_blocked_data_id
      )
    #endif
    // unblock if necessary
    task_unblock_threads(
      thread->process,
      TASK_THREAD_STATE_RPC_WAIT_FOR_RETURN,
      ( task_state_data_t ){ .data_size = backup->sync_return_blocked_data_id }
    );
  }
  // debug output
  #if defined( PRINT_RPC )
    DEBUG_OUTPUT(
      "backup->thread_state = %d, backup->thread_state_data.data_size = %llu\r\n",
      backup->thread_state,
      backup->thread_state_data.data_size
    )
  #endif
  // finally remove found entry
  assert( list_remove_item( thread->process->rpc_queue, backup->list_item, true ) );
  // get first list item
  auto item = thread->process->rpc_queue->first;
  // initialize next backup
  rpc_backup_t* next = nullptr;
  // loop through next
  while ( item ) {
    // get current item
    auto const tmp = ( rpc_backup_t* )( ( uintptr_t )item->data );
    // debug output
    #if defined( PRINT_RPC )
      DEBUG_OUTPUT( "%d: tmp = %p, tmp->active = %d\r\n",
        tmp->thread->process->id, ( void* )tmp, tmp->active ? 1 : 0 )
    #endif
    // handle not active
    if ( ! tmp->active && tmp->thread == thread ) {
      // set next
      next = tmp;
      // break
      break;
    }
    // go to next item
    item = item->next;
  }
  // handle next
  if ( next ) {
    // debug output
    #if defined( PRINT_RPC )
      DEBUG_OUTPUT( "next->thread_state = %d\r\n", next->thread_state )
      DEBUG_OUTPUT( "SPSR: %#"PRIx32"\r\n",
        ( ( cpu_register_context_t* )next->context )->reg.spsr )
      DUMP_REGISTER( next->context )
      DEBUG_OUTPUT( "Preparing another queued rpc entry\r\n" )
    #endif
    // return prepared invoke
    return rpc_generic_prepare_invoke( next, nullptr );
  }
  // return success
  return true;
}

/**
 * @fn bool rpc_generic_prepare_invoke(rpc_backup_t*, const void*)
 * @brief Prepare rpc invoke with backup data
 *
 * @param backup
 * @param context
 * @return
 */
bool rpc_generic_prepare_invoke( rpc_backup_t* backup, const void* context ) {
  // debug output
  #if defined( PRINT_RPC )
    DEBUG_OUTPUT( "rpc_generic_prepare_invoke( %p )!\r\n", backup )
  #endif
  // handle already prepared
  if ( backup->prepared ) {
    // debug output
    #if defined( PRINT_RPC )
      DEBUG_OUTPUT( "everything already prepared!\r\n" )
    #endif
    // set to active since it might have been deactivated beforehand
    backup->active = true;
    // set current active backup pointer
    backup->thread->current_active_backup = backup;
    // set handling interrupt flag if interrupt
    backup->thread->handling_interrupt = backup->is_interrupt;
    // reset thread state if thread is active and it was pushed to queued
    if ( backup->thread == task_thread_current_thread ) {
      // set to active if state is queued
      if ( TASK_THREAD_STATE_RPC_QUEUED == backup->thread->state ) {
        // set active state
        task_thread_set_state( backup->thread, TASK_THREAD_STATE_RPC_ACTIVE );
        // dequeue blocked
        task_queue_dequeue_blocked( backup->thread );
      }
      // invalidate instruction cache
      cache_invalidate_instruction_cache();
      // flush branch target
      cache_flush_branch_target();
    }
    // return success
    return true;
  }
  // get register context
  auto const proc = backup->thread->process;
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
    #if defined( PRINT_RPC )
      if ( wait_for_return_block ) {
        DEBUG_OUTPUT( "%d is blocked\r\n", backup->thread->process->id )
      }
    #endif
  }
  // enqueue only when state is set
  if (
    (
      TASK_THREAD_STATE_RPC_QUEUED == backup->thread->state
      || TASK_THREAD_STATE_RPC_ACTIVE == backup->thread->state
      || wait_for_return_block
    ) && ! backup->is_interrupt
  ) {
    // debug output
    #if defined( PRINT_RPC )
      DEBUG_OUTPUT( "%d is blocked, called from %d\r\n",
        backup->thread->process->id, backup->source ? backup->source->process->id : 0 )
      DEBUG_OUTPUT( "backup->thread->state = %d, pid = %d, backup->is_interrupt = %d / backup->is_timer = %d\r\n",
        backup->thread->state, backup->thread->process->id, backup->is_interrupt, backup->is_timer )
      DEBUG_OUTPUT( "%llu / %llu ( %d / %d - %d / %d ) / %d\r\n",
        task_thread_current_thread->vruntime, backup->thread->vruntime,
        task_thread_current_thread->process->id, backup->thread->process->id,
        task_thread_current_thread->id, backup->thread->id,
        task_thread_current_thread == backup->thread )
      auto const t = task_queue_peek();
      if ( t ) {
        DEBUG_OUTPUT( "%llu / %llu ( %d / %d - %d / %d ) / %d\r\n",
          t->vruntime, backup->thread->vruntime,
          t->process->id, backup->thread->process->id,
          t->id, backup->thread->id,
          t == backup->thread )
      }
    #endif
    // return success
    return true;
  }

  // unblock flag
  const bool unblock_thread = TASK_THREAD_STATE_RPC_WAIT_FOR_CALL == backup->thread->state
    || TASK_THREAD_STATE_RPC_WAIT_FOR_RETURN == backup->thread->state;

  // handle nested interrupts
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
    // handle origin is kernel and thread is current active. This can happen
    // when thread is calling e.g. finish svc and a fast interrupt occurs
    if (
      EVENT_ORIGIN_KERNEL == event_determine_origin( context )
      && backup->thread == task_thread_current_thread
    ) {
      // insert before active item
      backup->list_item = list_insert_item_after( backup->thread->process->rpc_queue,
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
      // debug output
        #if defined( PRINT_RPC )
        DEBUG_OUTPUT( "Duplicating backup of active one into new backup\r\n" )
        #endif
      // copy current restore logic from active to the backup since it is to be
      // invoked as next
      memcpy( backup->context, active->context, sizeof( cpu_register_context_t ) );
      backup->thread_state = active->thread_state;
      backup->thread_state_data.data_size = active->thread_state_data.data_size;
      // toggle squeezed in flag depending on has next or not
      backup->squeezed_in = backup->list_item->next;
      // return success
      return true;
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
    // set active to inactive
    active->active = false;
    // manipulate states and stuff of backup
    backup->thread_state = backup->thread->state;
    if ( TASK_THREAD_STATE_RPC_ACTIVE == backup->thread_state ) {
      backup->thread_state = TASK_THREAD_STATE_RPC_QUEUED;
    }
    backup->state_to_use = backup->thread->state;
    if ( TASK_THREAD_STATE_RPC_WAIT_FOR_RETURN == backup->thread_state ) {
      backup->state_to_use = TASK_THREAD_STATE_RPC_QUEUED;
    }
    backup->thread_state_data.data_size = backup->thread->state_data.data_size;
    memcpy( backup->context, backup->thread->current_context,
      sizeof( cpu_register_context_t ) );
    // toggle squeezed_in to true
    backup->squeezed_in = true;
    // debug output
    #if defined( PRINT_RPC )
      DEBUG_OUTPUT( "enqueue rpc before current active one for %d\r\n",
        backup->thread->process->id )
      DEBUG_OUTPUT( "cpu->reg.pc = %"PRIx32"\r\n",
        ( ( cpu_register_context_t* )backup->thread->current_context )->reg.pc )
      DEBUG_OUTPUT( "cpu->reg.spsr = %"PRIx32"\r\n",
        ( ( cpu_register_context_t* )backup->thread->current_context )->reg.spsr )
      DEBUG_OUTPUT( "cpu->reg.pc = %"PRIx32"\r\n",
        ( ( cpu_register_context_t* )backup->context )->reg.pc )
      DEBUG_OUTPUT( "cpu->reg.spsr = %"PRIx32"\r\n",
        ( ( cpu_register_context_t* )backup->context )->reg.spsr )
      DUMP_REGISTER( backup->context )
    #endif
  }

  // handle timer
  if (
    backup->thread->interruptable_sleep_timer
    && ! backup->thread->interruptable_sleep_timer->handled
  ) {
    // mark as handled to prevent raise of rpc
    backup->thread->interruptable_sleep_timer->handled = true;
    // get last rpc item
    auto const last_item = ( rpc_backup_t* )( ( uintptr_t )backup->thread->process->rpc_queue->last->data );
    // adjust restore state
    last_item->thread_state = TASK_THREAD_STATE_ACTIVE;
  }

  cpu_register_context_t* cpu = backup->thread->current_context;
  // debug output
  #if defined( PRINT_RPC )
    DUMP_REGISTER( cpu )
    DEBUG_OUTPUT( "Set parameters!\r\n" )
  #endif
  const uintptr_t sp = cpu->reg.sp;
  const uint32_t fpscr = cpu->reg.fpscr;
  // set pc with handler
  cpu->reg.pc = proc->rpc_handler & ~1U;
  cpu->reg.lr = 0;
  cpu->reg.sp = sp;
  cpu->reg.fpscr = fpscr;
  // align stack to max align
  const size_t alignment = cpu->reg.sp % alignof( max_align_t );
  if ( alignment ) {
    cpu->reg.sp -= alignment;
  }
  // reset spsr
  cpu->reg.spsr = CPSR_MODE_USER;
  // thumb mode stuff
  if ( ( uint32_t )proc->rpc_handler & 0x1 ) {
    // add thumb mode to spsr
    cpu->reg.spsr |= CPSR_THUMB;
  }
  // populate parameters
  // pass type => 32 bit
  cpu->reg.r0 = backup->type;
  // pass pid => 32 bit
  cpu->reg.r1 = ( size_t )backup->source->process->id;
  // pass data id => 64 bit
  cpu->reg.r2 = ( uint32_t )backup->data_id; // lower value
  cpu->reg.r3 = ( uint32_t )( ( backup->data_id >> 32 ) & 0xFFFFFFFF ); // higher value
  // pass origin data id => 64 bit
  cpu->reg.r4 = ( uint32_t )backup->origin_data_id;
  cpu->reg.r5 = ( uint32_t )( ( backup->origin_data_id >> 32 ) & 0xFFFFFFFF );
  // disable interrupts and fast interrupts for beginning
  if ( backup->is_interrupt ) {
    cpu->reg.spsr |= ( CPSR_FIQ_INHIBIT | CPSR_IRQ_INHIBIT | CPSR_ASYNC_ABORT_INHIBIT );
  }
  // set correct state ( set directly to active if it's the current thread
  // and state is rpc queued )
  if (
    backup->thread == task_thread_current_thread
    && backup->state_to_use == TASK_THREAD_STATE_RPC_QUEUED
  ) {
    task_thread_set_state( backup->thread, TASK_THREAD_STATE_RPC_ACTIVE );
  } else {
    task_thread_set_state( backup->thread, backup->state_to_use );
  }
  // unblock if necessary
  if ( unblock_thread ) {
    task_queue_dequeue_blocked( backup->thread );
  }
  // debug output
  #if defined( PRINT_RPC )
    DEBUG_OUTPUT( "RPC FOR %d with unblock %d / %"PRIu64"\r\n",
      backup->thread->process->id, unblock_thread, backup->thread->vruntime )
  #endif
  backup->prepared = true;
  backup->active = true;
  backup->thread->handling_interrupt = backup->is_interrupt;
  backup->thread->current_active_backup = backup;
  // handle current thread
  if ( backup->thread == task_thread_current_thread ) {
    // invalidate instruction cache
    cache_invalidate_instruction_cache();
    // flush branch target
    cache_flush_branch_target();
  }
  // debug output
  #if defined( PRINT_RPC )
    DUMP_REGISTER( cpu )
  #endif
  // return success
  return true;
}
