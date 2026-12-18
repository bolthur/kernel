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

#include "lib/stdlib.h"
#include "lib/string.h"
#include "lib/assert.h"
#include "lib/inttypes.h"
#include "timer.h"
#include "../library/collection/list/list.h"
#include "rpc/generic.h"
#include "debug/debug.h"
#include "lib/stdint.h"
#include "task/queue.h"
#if defined( PRINT_TIMER )
  #include "debug/debug.h"
#endif

static list_manager_t* timer_list;

/**
 * @fn size_t timer_generate_id(void)
 * @brief generate new callback id
 * @return
 */
uint64_t timer_generate_id( void ) {
  // current pid
  static uint64_t current = 0;
  // return new pid by simple increment
  return ++current;
}

/**
 * @fn bool timer_insert(list_manager_t*, const uint64_t)
 * @brief Timer insert callback
 * @param list
 * @param data
 * @return
 */
static bool timer_insert(
  list_manager_t* list,
  const uint64_t data
) {
  // push back if empty
  if ( list_empty( list ) ) {
    return list_push_back_data( list, data );
  }
  // get entry to add
  auto const entry_to_add = ( timer_callback_entry_t* )( ( uintptr_t )data );
  list_item_t* item = list->first;
  while ( item ) {
    // get pointer to current entry
    auto const entry = ( timer_callback_entry_t* )( ( uintptr_t )item->data );
    // debug output
    #if defined( PRINT_TIMER )
      DEBUG_OUTPUT(
        "entry->expire = %"PRIu64", entry_to_add->expire = %"PRIu64"\r\n",
        entry->expire, entry_to_add->expire
      )
    #endif
    // expire greater? => use previous one t
    if ( entry->expire > entry_to_add->expire ) {
      break;
    }
    // get to next item
    item = item->next;
  }
  // debug output
  #if defined( PRINT_TIMER )
    DEBUG_OUTPUT( "list = %p, item = %p, data = %p\r\n", list, item, ( void* )( ( uintptr_t )data ) )
  #endif
  // in case there is an item to insert before, insert it
  if ( item ) {
    return list_insert_data_before( list, item, data );
  }
  // there is no match, so insert it behind
  return list_push_back_data( list, data );
}

/**
 * @fn void timer_cleanup(list_item_t*)
 * @brief timer cleanup callback
 * @param item
 */
static void timer_cleanup( list_item_t* item ) {
  // clear possible thread reference
  auto const entry = ( const timer_callback_entry_t* )( ( uintptr_t )item->data );
  if ( entry->interruptable ) {
    entry->thread->interruptable_sleep_timer = nullptr;
  }
  // free if data is valid
  if ( item->data ) {
    free( ( void* )( ( uintptr_t )item->data ) );
  }
  // continue with default list cleanup
  list_default_cleanup( item );
}

/**
 * @fn int32_t timer_lookup(const list_item_t*, const uint64_t)
 * @brief lookup a timer
 * @param a
 * @param data
 * @return
 */
static int32_t timer_lookup( const list_item_t* a, const uint64_t data ) {
  auto const entry = ( const timer_callback_entry_t* )( ( uintptr_t )a->data );
  return entry->id == data ? 0 : 1;
}

/**
 * @fn void timer_init(void)
 * @brief timer init stuff
 */
void timer_init( void ) {
  // construct list
  timer_list = list_construct( timer_lookup, timer_cleanup, timer_insert );
  assert( timer_list )
  // call platform init
  timer_platform_init();
}

/**
 * @fn timer_callback_entry_t* timer_register_callback(task_thread_t*, size_t, uint64_t, bool)
 * @brief Register timer callback
 * @param thread
 * @param rpc_num
 * @param timeout
 * @param interruptable
 * @return
 */
timer_callback_entry_t* timer_register_callback(
  task_thread_t* thread,
  const size_t rpc_num,
  const uint64_t timeout,
  const bool interruptable
) {
  // reserve new entry structure
  timer_callback_entry_t* entry = malloc( sizeof( *entry ) );
  if ( ! entry ) {
    return nullptr;
  }
  // clear out
  memset( entry, 0, sizeof( *entry ) );
  // push back information
  entry->rpc = rpc_num;
  entry->thread = thread;
  entry->expire = timeout;
  entry->interruptable = interruptable;
  // generate id
  entry->id = timer_generate_id();
  // insert into ordered list
  if ( ! list_insert_data( timer_list, ( uintptr_t )entry ) ) {
    #if defined( PRINT_TIMER )
      DEBUG_OUTPUT( "Timer insert failed!\r\n" )
    #endif
    free( entry );
    return nullptr;
  }
  // push to thread if interruptable
  if ( interruptable ) {
    thread->interruptable_sleep_timer = entry;
  }
  // return structure
  return entry;
}

/**
 * @fn bool timer_unregister_callback(uint64_t)
 * @brief Unregister timer callback by id
 * @param id
 * @return
 */
bool timer_unregister_callback( const uint64_t id ) {
  // try to find item
  list_item_t* item = list_lookup_data( timer_list, id );
  if ( ! item ) {
    #if defined( PRINT_TIMER )
      DEBUG_OUTPUT( "No timer found with id %"PRIu64"\r\n", id )
    #endif
    return true;
  }
  // handle interruptable
  auto const entry = ( const timer_callback_entry_t* )( ( uintptr_t )item->data );
  if ( entry->interruptable ) {
    entry->thread->interruptable_sleep_timer = nullptr;
  }
  #if defined( PRINT_TIMER )
    DEBUG_OUTPUT( "Clearing timer with id %"PRIu64"\r\n", id )
  #endif
  // remove item
  return list_remove_item( timer_list, item, true );
}

/**
 * @fn void timer_handle_vruntime(const void*)
 * @brief Function to handle vruntime update
 * @param context
 */
void timer_handle_vruntime( const void* context ) {
  // get possible next thread
  auto const thread = task_queue_peek();
  // handle no thread or no current thread
  if ( ! thread || ! task_thread_current_thread ) {
    // increase vruntime
    timer_increase_vruntime( task_thread_current_thread );
    // skip rest
    return;
  }
  // assert not current thread
  assert( thread != task_thread_current_thread );
  // handle vruntime smaller than current one
  if (
    EVENT_ORIGIN_USER == event_determine_origin( context )
    && thread->vruntime < task_thread_current_thread->vruntime
  ) {
    // schedule process
    event_enqueue( EVENT_PROCESS );
    // skip rest
    return;
  }
  // increase vruntime
  timer_increase_vruntime( task_thread_current_thread );
}

/**
 * @fn void timer_increase_vruntime( task_thread_t* )
 * @brief Helper to increase vruntime
 * @param thread thread to update vruntime of
 */
void timer_increase_vruntime( task_thread_t* thread ) {
  // handle no valid thread
  if ( ! thread ) {
    return;
  }
  // get nanoseconds now and delta to last exec
  const uint64_t now = timer_get_nano_seconds();
  const uint64_t delta_exec = now - thread->exec_start;
  // handle 0
  if ( 0 >= delta_exec ) {
    return;
  }
  // set exec start
  thread->exec_start = now;
  // calculate vruntime and increase it
  const uint128_t delta_vruntime = ( ( uint128_t )delta_exec * TASK_THREAD_NICE_LEVEL_0 ) / thread->weight;
  thread->vruntime += ( uint64_t )delta_vruntime;
  // update min vruntime
  task_queue_update_min_vruntime( thread );
}

/**
 * @fn void timer_handle_callback(const void*)
 * @brief Handle expired timers
 * @param context
 */
void timer_handle_callback( const void* context ) {
  // skip if list is empty
  if ( list_empty( timer_list ) ) {
    return;
  }
  // get current tick
  const uint64_t tick = timer_get_current_tick_value();
  list_item_t* current = timer_list->first;
  // loop through handles
  while( current ) {
    auto const entry = ( timer_callback_entry_t* )( ( uintptr_t )current->data );
    // debug output
    #if defined( PRINT_TIMER )
      DEBUG_OUTPUT( "id = %zu, tick = %zu, entry->expire = %zu, handled = %d\r\n",
        entry->id, tick, entry->expire, entry->handled ? 1 : 0 )
    #endif
    // break if tick is smaller than expire
    if ( entry->expire > tick ) {
      break;
    }
    // debug output
    #if defined( PRINT_TIMER )
      auto const peek = task_queue_peek();
      DEBUG_OUTPUT(
        "rpc = %zu, id = %"PRIu64" thread = %p, thread->process = %p, handled = %d, vruntime = %"PRIu64" / %"PRIu64" / %"PRIu64"\r\n",
        entry->rpc,
        entry->id,
        entry->thread,
        entry->thread->process,
        entry->handled,
        entry->thread->vruntime,
        task_queue_min_vruntime(),
        peek ? peek->vruntime : ( uint64_t )0
      )
    #endif
    // raise rpc without data if not handled
    if ( ! entry->handled ) {
      // raise rpc
      rpc_backup_t* rpc = rpc_generic_raise(
        entry->thread,
        entry->thread->process,
        entry->rpc,
        nullptr,
        0,
        entry->thread,
        false,
        entry->id,
        true,
        false,
        true,
        context
      );
      // debug output
      #if defined( PRINT_TIMER )
        DEBUG_OUTPUT( "entry->id = %zu\r\n", entry->id )
      #endif
      // handle error by skip
      if ( ! rpc ) {
        // debug output
        #if defined( PRINT_TIMER )
          DEBUG_OUTPUT( "Unable to raise rpc for %d\r\n", entry->thread->process->id )
        #endif
        current = current->next;
        continue;
      }
      // set try to switch to if not set or weight is smaller
      if (
        ! task_thread_try_switch_to
        || task_thread_try_switch_to->weight < entry->thread->weight
      ) {
        if ( entry->thread != task_thread_current_thread ) {
          task_thread_try_switch_to = entry->thread;
        }
      }
      // in case we're executed from user and thread is not current thread trigger process
      if (
        EVENT_ORIGIN_USER == event_determine_origin( context )
        && task_thread_try_switch_to
      ) {
        event_enqueue( EVENT_PROCESS );
      }
    }
    // cache current and set to next
    list_item_t* to_remove = current;
    // switch to next
    current = current->next;
    // remove from list
    if ( ! list_remove_item( timer_list, to_remove, true ) ) {
      // debug output
      #if defined( PRINT_TIMER )
        DEBUG_OUTPUT( "Error while removing timer from list\r\n" )
      #endif
      // FIXME: remove 'rpc'
    }
  }
}
