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

#include <errno.h>
#include "../lib/inttypes.h"
#include "../lib/assert.h"
#include "../lib/stdlib.h"
#include "../lib/string.h"
#include "../lib/stdio.h"
#include "../lib/tar.h"
#include "../lib/duplicate.h"
#include "../interrupt.h"
#include "../elf.h"
#include "../initrd.h"
#include "../cache.h"
#include "../mm/phys.h"
#include "../mm/virt.h"
#include "../mm/shared.h"
#if defined( PRINT_PROCESS )
  #include "../debug/debug.h"
#endif
#include "../debug/debug.h"
#include "queue.h"
#include "process.h"
#include "thread.h"
#include "stack.h"
#include "../entry.h"
#include "../rpc/queue.h"
#include "../rpc/generic.h"

/**
 * @brief Process management structure
 */
task_manager_t* process_manager = nullptr;

/**
 * @fn int32_t process_compare_id(const avl_node_t*, const avl_node_t*)
 * @brief Compare id callback necessary for avl tree
 *
 * @param a
 * @param b
 * @return
 */
static int32_t process_compare_id(
  const avl_node_t* a,
  const avl_node_t* b
) {
  // debug output
  #if defined( PRINT_PROCESS )
    DEBUG_OUTPUT( "a = %p, b = %p\r\n", a, b )
    DEBUG_OUTPUT(
      "a->data = %zu, b->data = %zu\r\n",
      ( size_t )a->data,
      ( size_t )b->data
    )
  #endif

  // -1 if address of a->data is greater than address of b->data
  if ( ( pid_t )a->data > ( pid_t )b->data ) {
    return -1;
  // 1 if address of b->data is greater than address of a->data
  } else if ( ( pid_t )b->data > ( pid_t )a->data ) {
    return 1;
  }

  // equal => return 0
  return 0;
}

/**
 * @fn int32_t process_lookup_id(const avl_node_t*, const void*)
 * @brief Compare id callback necessary for avl tree lookup
 *
 * @param a
 * @param b
 * @return
 */
static int32_t process_lookup_id(
  const avl_node_t* a,
  const uint64_t b
) {
  // debug output
  #if defined( PRINT_PROCESS )
    DEBUG_OUTPUT( "a = %p, b = %p\r\n", a, b )
    DEBUG_OUTPUT(
      "a->data = %d, b->data = %d\r\n",
      ( pid_t )a->data,
      ( pid_t )b
    )
  #endif
  // -1 if address of a->data is greater than address of b->data
  if ( ( pid_t )a->data > ( pid_t )b) {
    return -1;
  }
  // 1 if address of b->data is greater than address of a->data
  if ( ( pid_t )b > ( pid_t )a->data ) {
    return 1;
  }
  // equal => return 0
  return 0;
}

/**
 * @fn void task_process_free(task_process_t*)
 * @brief Helper to destroy process structure
 *
 * @param proc process structure to free
 */
static void task_process_free( task_process_t* proc ) {
  // handle invalid
  if ( ! proc ) {
    return;
  }
  // remove node
  avl_remove_by_node( process_manager->process_id, &proc->node_id );
  // destroy context if existing
  if ( proc->virtual_context ) {
    // unmap all mapped shared memory areas
    assert( shared_memory_cleanup_process( proc ) )
    // destroy context
    assert( virt_destroy_context( proc->virtual_context, false ) )
    // destroy mailbox
    if ( proc->rpc_mailbox ) {
      free( proc->rpc_mailbox );
    }
    // unset rpc mailbox stuff
    proc->rpc_mailbox = nullptr;
    proc->rpc_mailbox_virt = 0;
  }
  // set to nullptr
  proc->virtual_context = nullptr;
  // destroy stack manager
  if ( proc->thread_stack_manager ) {
    task_stack_manager_destroy( proc->thread_stack_manager );
  }
  // destroy free thread list
  if ( proc->thread_list ) {
    list_destruct( proc->thread_list );
  }
  // free registered interrupts
  if ( proc->registered_interrupts ) {
    free( proc->registered_interrupts );
  }
  // destroy rpc stuff
  rpc_generic_destroy( proc );
  // free finally structure itself
  free( proc );
}

/**
 * @fn int32_t cleanup_process_lookup_id(const list_item_t*, const uint64_t)
 * @brief Compare id callback necessary for cleanup list
 *
 * @param a
 * @param data
 * @return
 */
static int32_t cleanup_process_lookup_id(
  const list_item_t* a,
  const uint64_t data
) {
  auto const process = ( const task_process_t* )( ( uintptr_t )a->data );
  return process->id == ( pid_t )data ? 0 : 1;
}

/**
 * @fn void_t cleanup_process_delete(list_item_t*)
 * @brief cleanup process list delete helper
 *
 * @param a
 * @return
 */
static void cleanup_process_delete( list_item_t* a ) {
  auto const process = ( task_process_t* )( ( uintptr_t )a->data );
  task_process_free( process );
  list_default_cleanup( a );
}

/**
 * @fn bool task_process_init(void)
 * @brief Initialize task process manager
 *
 * @return
 */
bool task_process_init( void ) {
  // check parameter
  if ( process_manager ) {
    return false;
  }

  // reserve space for management structures
  process_manager = malloc( sizeof( *process_manager ) );
  // check parameter
  if ( ! process_manager ) {
    // debug output
    #if defined( PRINT_PROCESS )
      DEBUG_OUTPUT( "error while reserving space for process manager\r\n" )
    #endif
    return false;
  }
  // prepare structure
  memset( process_manager, 0, sizeof( *process_manager ) );

  // create tree for managing processes by id
  process_manager->process_id = avl_create_tree( process_compare_id, process_lookup_id, nullptr );
  // handle error
  if ( ! process_manager->process_id ) {
    // debug output
    #if defined( PRINT_PROCESS )
      DEBUG_OUTPUT( "process id tree failed\r\n" )
    #endif
    free( process_manager );
    return false;
  }
  if ( ! task_queue_init() ) {
    // debug output
    #if defined( PRINT_PROCESS )
      DEBUG_OUTPUT( "task queue init failed\r\n" )
    #endif
    avl_destroy_tree( process_manager->process_id );
    free( process_manager );
    return false;
  }

  // create cleanup list
  process_manager->process_to_cleanup = list_construct(
    cleanup_process_lookup_id,
    cleanup_process_delete,
    nullptr
  );
  if ( ! process_manager->process_to_cleanup ) {
    // debug output
    #if defined( PRINT_PROCESS )
      DEBUG_OUTPUT( "process_to_cleanup failed\r\n" )
    #endif
    avl_destroy_tree( process_manager->process_id );
    task_queue_destroy();
    free( process_manager );
    return false;
  }
  process_manager->thread_to_cleanup = list_construct( nullptr, nullptr, nullptr );
  if ( ! process_manager->thread_to_cleanup ) {
    // debug output
    #if defined( PRINT_PROCESS )
      DEBUG_OUTPUT( "thread_to_cleanup failed\r\n" )
    #endif
    list_destruct( process_manager->process_to_cleanup );
    avl_destroy_tree( process_manager->process_id );
    task_queue_destroy();
    free( process_manager );
    return false;
  }
  // register process switch event
  if ( ! event_bind( EVENT_PROCESS, task_process_schedule, true ) ) {
    // debug output
    #if defined( PRINT_PROCESS )
      DEBUG_OUTPUT( "bind failed\r\n" )
    #endif
    list_destruct( process_manager->thread_to_cleanup );
    list_destruct( process_manager->process_to_cleanup );
    task_queue_destroy();
    avl_destroy_tree( process_manager->process_id );
    free( process_manager );
    return false;
  }
  // register cleanup
  if ( ! event_bind( EVENT_PROCESS_CLEANUP, task_process_cleanup, true ) ) {
    // debug output
    #if defined( PRINT_PROCESS )
      DEBUG_OUTPUT( "bind failed\r\n" )
    #endif
    event_unbind( EVENT_PROCESS, task_process_schedule, true );
    list_destruct( process_manager->thread_to_cleanup );
    list_destruct( process_manager->process_to_cleanup );
    task_queue_destroy();
    avl_destroy_tree( process_manager->process_id );
    free( process_manager );
    return false;
  }
  if ( ! event_bind( EVENT_PROCESS_CLEANUP, task_thread_cleanup, true ) ) {
    // debug output
    #if defined( PRINT_PROCESS )
      DEBUG_OUTPUT( "bind failed\r\n" )
    #endif
    event_unbind( EVENT_PROCESS_CLEANUP, task_process_cleanup, true );
    event_unbind( EVENT_PROCESS, task_process_schedule, true );
    list_destruct( process_manager->thread_to_cleanup );
    list_destruct( process_manager->process_to_cleanup );
    task_queue_destroy();
    avl_destroy_tree( process_manager->process_id );
    free( process_manager );
    return false;
  }
  // return success
  return true;
}

/**
 * @fn pid_t task_process_generate_id(void)
 * @brief Method to generate new process id
 *
 * @return size_t generated process id
 */
pid_t task_process_generate_id( void ) {
  // current pid
  static pid_t current = 0;
  // return new pid by simple increment
  return ++current;
}

/**
 * @fn task_process_t* task_process_create(pid_t)
 * @brief Method to create new process
 *
 * @param parent parent process id
 * @return
 */
task_process_t* task_process_create( const pid_t parent ) {
  // check manager
  if ( ! process_manager ) {
    return nullptr;
  }

  // debug output
  #if defined( PRINT_PROCESS )
    DEBUG_OUTPUT( "task_process_create( %d ) called\r\n", parent )
  #endif

  // reserve space for process structure
  task_process_t* process = malloc( sizeof( *process ) );
  // check
  if ( ! process ) {
    return nullptr;
  }
  // debug output
  #if defined( PRINT_PROCESS )
    DEBUG_OUTPUT( "Reserved space for process structure at %p\r\n", process )
  #endif

  // prepare structure
  memset( process, 0, sizeof( task_process_t ) );
  // populate process structure
  process->id = task_process_generate_id();
  // setup free thread list
  process->thread_list = task_thread_init();
  if ( ! process->thread_list ) {
    task_process_free( process );
    return nullptr;
  }
  // cache priority and parent
  process->parent = parent;
  // create stack manager
  process->thread_stack_manager = task_stack_manager_create();
  if ( ! process->thread_stack_manager ) {
    task_process_free( process );
    return nullptr;
  }
  // create context only for user processes
  process->virtual_context = virt_create_context( VIRT_CONTEXT_TYPE_USER );
  // handle error
  if ( ! process->virtual_context ) {
    task_process_free( process );
    return nullptr;
  }

  // prepare node
  avl_prepare_node( &process->node_id, ( uint64_t )process->id );
  // add process to tree
  if ( ! avl_insert_by_node( process_manager->process_id, &process->node_id ) ) {
    task_process_free( process );
    return nullptr;
  }
  // return process
  return process;
}

/**
 * @fn task_process_t* task_process_fork(task_thread_t*)
 * @brief Generate complete copy of process to fork
 *
 * @param thread_calling calling thread containing process information
 * @return forked process structure or nullptr
 */
task_process_t* task_process_fork( const task_thread_t* thread_calling ) {
  #if defined( PRINT_PROCESS )
    DEBUG_OUTPUT( "Allocate process structure\r\n" )
  #endif
  // reserve new process structure
  task_process_t* forked = malloc( sizeof( *forked ) );
  if ( ! forked ) {
    return nullptr;
  }
  memset( forked, 0, sizeof( task_process_t ) );
  task_process_t* proc = thread_calling->process;

  // prepare dynamic data structures
  #if defined( PRINT_PROCESS )
    DEBUG_OUTPUT( "Initialize thread manager\r\n" )
  #endif
  // setup free thread list
  forked->thread_list = task_thread_init();
  if ( ! forked->thread_list ) {
    task_process_free( forked );
    return nullptr;
  }
  #if defined( PRINT_PROCESS )
    DEBUG_OUTPUT( "Initialize thread stack manager\r\n" )
  #endif
  forked->thread_stack_manager = task_stack_manager_create();
  if ( ! forked->thread_stack_manager ) {
    task_process_free( forked );
    return nullptr;
  }
  // fork shared memory structures
  #if defined( PRINT_PROCESS )
    DEBUG_OUTPUT( "Handling shared memory\r\n" )
  #endif
  if ( ! shared_memory_fork( proc, forked ) ) {
    task_process_free( forked );
    return nullptr;
  }
  // fork virtual context
  #if defined( PRINT_PROCESS )
    DEBUG_OUTPUT( "Fork virtual context\r\n" )
  #endif
  forked->virtual_context = virt_fork_context( proc->virtual_context, forked );
  if ( ! forked->virtual_context ) {
    task_process_free( forked );
    return nullptr;
  }
  // create message queue if existing
  #if defined( PRINT_PROCESS )
    DEBUG_OUTPUT( "RPC queue setup\r\n" )
  #endif
  if ( proc->rpc_queue && ! rpc_queue_setup( forked ) ) {
    task_process_free( forked );
    return nullptr;
  }
  // erase mailbox if existing
  forked->rpc_mailbox_size = proc->rpc_mailbox_size;
  if ( proc->rpc_mailbox_virt && proc->rpc_mailbox ) {
    #if defined( PRINT_PROCESS )
      DEBUG_OUTPUT( "Clearing mailbox stuff\r\n" )
    #endif
    // calculate pages
    const uint32_t mailbox_pages = forked->rpc_mailbox_size / PAGE_SIZE;
    // allocate physical array
    forked->rpc_mailbox = malloc( sizeof( uint64_t ) * mailbox_pages );
    if ( ! forked->rpc_mailbox ) {
      task_process_free( forked );
      return nullptr;
    }
    // populate mailbox physical
    for ( size_t i = 0; i < mailbox_pages; i++ ) {
      forked->rpc_mailbox[ i ] = virt_get_mapped_address_in_context(
        forked->virtual_context, proc->rpc_mailbox_virt + i * PAGE_SIZE );
    }
    forked->rpc_mailbox_virt = proc->rpc_mailbox_virt;
    const uintptr_t tmp = virt_map_temporary_range( forked->rpc_mailbox, forked->rpc_mailbox_size );
    if ( ! tmp ) {
      task_process_free( forked );
      return nullptr;
    }
    memset( ( void* )tmp, 0, forked->rpc_mailbox_size );
    virt_unmap_temporary( tmp, forked->rpc_mailbox_size );
  }
  // copy rpc handler and rpc ready flag
  forked->rpc_handler = proc->rpc_handler;
  forked->rpc_ready = proc->rpc_ready;

  // populate data normal data
  forked->id = task_process_generate_id();
  forked->parent = proc->id;

  // prepare node
  avl_prepare_node( &forked->node_id, ( uint64_t )forked->id );
  // add process to tree
  #if defined( PRINT_PROCESS )
    DEBUG_OUTPUT( "Insert node into process tree\r\n" )
  #endif
  if ( ! avl_insert_by_node( process_manager->process_id, &forked->node_id ) ) {
    task_process_free( forked );
    return nullptr;
  }

  #if defined( PRINT_PROCESS )
    DEBUG_OUTPUT( "Looping through threads\r\n" )
  #endif
  auto current = proc->thread_list->first;
  while ( current ) {
    // get thread
    auto const thread = ( task_thread_t* )( ( uintptr_t )current->data );
    // try to fork it
    if ( ! task_thread_fork( forked, thread ) ) {
      task_process_free( forked );
      return nullptr;
    }
    current = current->next;
  }

  return forked;
}

/**
 * @fn void task_process_cleanup(event_origin_t, void*)
 * @brief Task process cleanup handling
 *
 * @param origin
 * @param context
 */
void task_process_cleanup(
  [[maybe_unused]] event_origin_t origin,
  [[maybe_unused]] void* context
) {
  if ( ! process_manager->process_to_cleanup->first ) {
    return;
  }
  list_item_t* current = process_manager->process_to_cleanup->first;
  // loop
  while ( current ) {
    // get process from item
    auto const proc = ( task_process_t* )( ( uintptr_t )current->data );
    // check for running thread
    auto current_thread = proc->thread_list->first;
    bool skip = false;
    while ( current_thread ) {
      // get thread
      auto const thread = ( task_thread_t* )( ( uintptr_t )current_thread->data );
      // check for active
      if ( thread->state != TASK_THREAD_STATE_KILL ) {
        skip = true;
        break;
      }
      // get next thread
      current_thread = current_thread->next;
    }
    // skip
    if ( skip ) {
      // debug output
      #if defined( PRINT_PROCESS )
        DEBUG_OUTPUT( "Skip process with id %d!\r\n", proc->id )
      #endif
      continue;
    }
    // debug output
    #if defined( PRINT_PROCESS )
      DEBUG_OUTPUT( "Cleanup process with id %d!\r\n", proc->id )
    #endif
    // cache current for removal, cleanup helper destroys process completely
    list_item_t* remove = current;
    // head over to next
    current = current->next;
    // remove list item
    list_remove_item( process_manager->process_to_cleanup, remove, true );
  }
}

/**
 * @fn bool task_process_prepare_init(task_process_t*)
 * @brief Prepare init process by mapping ramdisk and optional archticture depending and pass it via argv
 *
 * @param proc init process structure
 * @return bool true on success, else false
 */
bool task_process_prepare_init( task_process_t* proc ) {
  // debug output
  #if defined( PRINT_PROCESS )
    DEBUG_OUTPUT( "task_process_prepare_init( %p )\r\n", proc )
  #endif

  tar_header_t* ramdisk = tar_lookup_file(
    initrd_get_start_address(),
    "ramdisk.tar.gz"
  );
  // handle error
  if ( ! ramdisk ) {
    return false;
  }
  // Get file address and size
  const uintptr_t ramdisk_file = ( uintptr_t )tar_file( ramdisk );
  const size_t ramdisk_file_size = tar_size( ramdisk );
  // debug output
  #if defined( PRINT_PROCESS )
    DEBUG_OUTPUT( "ramdisk file name %s\r\n", ramdisk->file_name )
    DEBUG_OUTPUT( "File size: %#zx\r\n", ramdisk_file_size )
  #endif
  // round up size
  const size_t rounded_ramdisk_file_size = ROUND_UP_TO_FULL_PAGE( ramdisk_file_size );
  // debug output
  #if defined( PRINT_PROCESS )
    DEBUG_OUTPUT( "rounded size: %#zx\r\n", rounded_ramdisk_file_size )
  #endif
  // get physical area
  uint64_t* phys_address_ramdisk = phys_find_free_page_range_random(
    rounded_ramdisk_file_size,
    PHYS_MEMORY_TYPE_NORMAL
  );
  // debug output
  #if defined( PRINT_PROCESS )
    DEBUG_OUTPUT( "phys address: %#llx\r\n", phys_address_ramdisk )
  #endif
  if( ! phys_address_ramdisk ) {
    return false;
  }
  // map temporary
  const uintptr_t ramdisk_tmp = virt_map_temporary_range(
    phys_address_ramdisk,
    rounded_ramdisk_file_size
  );
  if ( !ramdisk_tmp ) {
    phys_free_page_range_random( phys_address_ramdisk, rounded_ramdisk_file_size );
    return false;
  }
  // copy over content
  memcpy( ( void* )ramdisk_tmp, ( void* )ramdisk_file, ramdisk_file_size );
  // unmap again
  virt_unmap_temporary( ramdisk_tmp, ( size_t )rounded_ramdisk_file_size );
  // find free page range
  const uintptr_t proc_ramdisk_start = virt_find_free_page_range(
    proc->virtual_context,
    rounded_ramdisk_file_size,
    0
  );
  if ( ! proc_ramdisk_start ) {
    phys_free_page_range_random( phys_address_ramdisk, rounded_ramdisk_file_size );
    return false;
  }
  // map ramdisk
  if ( ! virt_map_address_range(
    proc->virtual_context,
    proc_ramdisk_start,
    phys_address_ramdisk,
    rounded_ramdisk_file_size,
    VIRT_MEMORY_TYPE_NORMAL,
    VIRT_PAGE_TYPE_READ | VIRT_PAGE_TYPE_WRITE
  ) ) {
    phys_free_page_range_random( phys_address_ramdisk, rounded_ramdisk_file_size );
    return false;
  }
  // free up array since everything was mapped
  free( phys_address_ramdisk );

  char str_ramdisk[ 20 ];
  char str_ramdisk_size[ 20 ];
  sprintf( str_ramdisk, "%#"PRIxPTR"\0", proc_ramdisk_start );
  sprintf( str_ramdisk_size, "%#zx\0", ramdisk_file_size );

  // get thread
  if ( ! proc->thread_list->first || ! proc->thread_list->first->data ) {
    return false;
  }
  auto const thread = ( task_thread_t* )( ( uintptr_t )proc->thread_list->first->data );

  // empty env for init
  char* env[] = { nullptr, };
  // arch related
  const uintptr_t proc_additional_start = task_process_prepare_init_arch( proc );
  if ( proc_additional_start ) {
    char str_additional[ 20 ];
    sprintf( str_additional, "%#"PRIxPTR"\0", proc_additional_start );
    char* arg[] = {
      "daemon:/init", str_ramdisk, str_ramdisk_size, str_additional, nullptr, };
    assert( task_thread_push_arguments( thread, arg, env ) )
  } else {
    char* arg[] = { "daemon:/init", str_ramdisk, str_ramdisk_size, nullptr, };
    assert( task_thread_push_arguments( thread, arg, env ) )
  }

  return true;
}

/**
 * @fn task_process_t* task_process_get_by_id(pid_t)
 * @brief Get task structure by id
 *
 * @param pid
 * @return
 */
task_process_t* task_process_get_by_id( const pid_t pid ) {
  // lookup process id tree
  avl_node_t* found = avl_find_by_data( process_manager->process_id, ( uint64_t )pid );
  // handle not existing
  if ( ! found ) {
    return nullptr;
  }
  // return found entry
  return TASK_PROCESS_GET_BLOCK_ID( found );
}

/**
 * @fn void task_process_prepare_kill(task_process_t*)
 * @brief Prepare process kill
 * @param proc
 */
void task_process_prepare_kill( task_process_t* proc ) {
  // debug output
  #if defined( PRINT_PROCESS )
    DEBUG_OUTPUT( "Prepare kill of process %d\r\n", proc->id )
  #endif
  // get first thread
  auto current = proc->thread_list->first;
  // loop through all threads set appropriate state for kill
  while ( current ) {
    // get thread
    auto const thread = ( task_thread_t* )( ( uintptr_t )current->data );
    // set process state
    task_thread_set_state( thread, TASK_THREAD_STATE_KILL );
    // get next thread
    current = current->next;
  }
  // unregister possible interrupts
  interrupt_unregister_process( proc );
  // push process to clean up list
  list_push_back_data( process_manager->process_to_cleanup, ( uintptr_t )proc );
  // trigger schedule and cleanup
  event_enqueue( EVENT_PROCESS );
  event_enqueue( EVENT_PROCESS_CLEANUP );
}

/**
 * @fn void unmap_replace_random(size_t)
 * @brief Unmap replace random area
 * @param size
 */
static void unmap_replace_random( const size_t size ) {
  // allocate space
  const uintptr_t end = KERNEL_AREA_PROCESS_REPLACE_START + size;
  for (
    uintptr_t start = KERNEL_AREA_PROCESS_REPLACE_START;
    start < end;
    start += PAGE_SIZE
  ) {
    virt_unmap_address( virt_current_kernel_context, start, true );
  }
}

/**
 * @fn int map_replace_random(size_t)
 * @brief Map replace random area
 * @param size
 * @return
 */
static int map_replace_random( const size_t size ) {
  // allocate space
  const uintptr_t end = KERNEL_AREA_PROCESS_REPLACE_START + size;
  for (
    uintptr_t start = KERNEL_AREA_PROCESS_REPLACE_START;
    start < end;
    start += PAGE_SIZE
  ) {
    // map address
    const bool result = virt_map_address_random(
      virt_current_kernel_context,
      start,
      VIRT_MEMORY_TYPE_NORMAL,
      VIRT_PAGE_TYPE_READ | VIRT_PAGE_TYPE_WRITE
    );
    // handle failure
    if ( ! result ) {
      // unmap random
      unmap_replace_random( KERNEL_AREA_PROCESS_REPLACE_START - start );
      // return nomem
      return -ENOMEM;
    }
  }
  return 0;
}

/**
 * @fn int task_process_replace(task_process_t*, uint32_t, uintptr_t, const char**, const char**)
 * @brief Replace current process with elf image
 *
 * @param proc
 * @param nice_level
 * @param elf
 * @param argv
 * @param env
 * @return
 */
int task_process_replace(
  task_process_t* proc,
  const int32_t nice_level,
  const uintptr_t elf,
  const char** argv,
  const char** env
) {
  const bool replace_current_thread = task_thread_current_thread->process == proc;
  #if defined( PRINT_PROCESS )
    DEBUG_OUTPUT(
      "task_thread_current_thread->process = %p, proc = %p\r\n",
      task_thread_current_thread->process, proc
    )
  #endif

  #if defined( PRINT_PROCESS )
    DEBUG_OUTPUT( "Duplicate argv\r\n" )
  #endif
  // save argv and env if existing
  char** tmp_argv = duplicate( argv );
  if ( ! tmp_argv ) {
    return -ENOMEM;
  }
  #if defined( PRINT_PROCESS )
    DEBUG_OUTPUT( "Duplicate env\r\n" )
  #endif
  char** tmp_env = duplicate( env );
  if ( ! tmp_env ) {
    free( tmp_argv );
    return -ENOMEM;
  }

  #if defined( PRINT_PROCESS )
    DEBUG_OUTPUT( "Preparing to load image\r\n" )
  #endif
  // save image temporary
  const size_t image_size = elf_image_size( ( uintptr_t )elf );
  #if defined( PRINT_PROCESS )
    DEBUG_OUTPUT( "image_size = %#zx\r\n", image_size )
  #endif
  // map random place for image
  const int result = map_replace_random( image_size );
  if ( 0 != result ) {
    free( tmp_argv );
    free( tmp_env );
    return result;
  }
  // set image
  auto const image = ( void* )KERNEL_AREA_PROCESS_REPLACE_START;
  // copy over image
  #if defined( PRINT_PROCESS )
    DEBUG_OUTPUT( "image = %p\r\n", image )
  #endif
  memcpy_unsafe_src( image, ( void* )elf, image_size );

  // invalidate data cache
  cache_clean_invalidate_mva( ( uintptr_t )image, image_size );
  // invalidate instruction cache
  cache_invalidate_instruction_cache();

  // clear all assigned shared areas
  if ( ! shared_memory_cleanup_process( proc ) ) {
    free( tmp_argv );
    free( tmp_env );
    unmap_replace_random( image_size );
    task_process_prepare_kill( proc );
    return -ENOMEM;
  }

  // destroy virtual context
  if ( ! virt_destroy_context( proc->virtual_context, true ) ) {
    free( tmp_argv );
    free( tmp_env );
    unmap_replace_random( image_size );
    task_process_prepare_kill( proc );
    return -ENOMEM;
  }

  // unset rpc stuff
  proc->rpc_mailbox = nullptr;
  proc->rpc_mailbox_virt = 0;

  // destroy free thread list
  if ( proc->thread_list ) {
    #if defined( PRINT_PROCESS )
      DEBUG_OUTPUT( "thread_list = %p\r\n", proc->thread_list )
    #endif
    list_destruct( proc->thread_list );
  }
  // destroy stack manager
  if ( proc->thread_stack_manager ) {
    #if defined( PRINT_PROCESS )
      DEBUG_OUTPUT( "stack manager = %p\r\n", proc->thread_stack_manager )
    #endif
    task_stack_manager_destroy( proc->thread_stack_manager );
  }

  // unset current thread in case we're replacing current thread
  if ( replace_current_thread ) {
    task_thread_current_thread = nullptr;
  }

  proc->thread_stack_manager = task_stack_manager_create();
  if ( ! proc->thread_stack_manager ) {
    free( tmp_argv );
    free( tmp_env );
    unmap_replace_random( image_size );
    task_process_prepare_kill( proc );
    return -ENOMEM;
  }
  // setup free thread list
  proc->thread_list = task_thread_init();
  if ( ! proc->thread_list ) {
    free( tmp_argv );
    free( tmp_env );
    unmap_replace_random( image_size );
    task_process_prepare_kill( proc );
    return -ENOMEM;
  }

  // load elf image
  const uintptr_t init_entry = elf_load( ( uintptr_t )image, proc );
  if ( ! init_entry ) {
    free( tmp_argv );
    free( tmp_env );
    unmap_replace_random( image_size );
    task_process_prepare_kill( proc );
    return -ENOMEM;
  }

  // add thread
  task_thread_t* new_current = task_thread_create( init_entry, proc, nice_level );
  if ( ! new_current ) {
    free( tmp_argv );
    free( tmp_env );
    unmap_replace_random( image_size );
    task_process_prepare_kill( proc );
    return -ENOMEM;
  }
  #if defined( PRINT_PROCESS )
    DEBUG_OUTPUT(
      "new_current->current_context = %p\r\n",
      new_current->current_context
    )
  #endif

  // push arguments and environment
  if ( ! task_thread_push_arguments( new_current, tmp_argv, tmp_env ) ) {
    free( tmp_argv );
    free( tmp_env );
    unmap_replace_random( image_size );
    task_process_prepare_kill( proc );
    return -ENOMEM;
  }

  // free temporary stuff
  unmap_replace_random( image_size );
  free( tmp_argv );
  free( tmp_env );

  // replace new current thread
  if ( replace_current_thread ) {
    // debug output
    #if defined( PRINT_PROCESS )
      DEBUG_OUTPUT( "Replace current thread!\r\n" )
    #endif
    // dequeue new current thread again
    task_queue_dequeue_specific( new_current );
    // replace current thread pointer
    task_thread_set_current( new_current );
    // set context again
    virt_set_context( task_thread_current_thread->process->virtual_context );
    // flush everything
    virt_flush_complete();
  }
  return 0;
}

/**
 * @fn pid_t task_unblock_threads(task_process_t*, task_thread_state_t, task_state_data_t)
 * @brief Helper to unblock threads of process by thread state and data
 *
 * @param proc
 * @param necessary_thread_state
 * @param necessary_thread_data
 * @returns id of unblocked process
 */
pid_t task_unblock_threads(
  const task_process_t* proc,
  const task_thread_state_t necessary_thread_state,
  const task_state_data_t necessary_thread_data
) {
  auto current = task_queue_get_first_blocked();
  while ( current ) {
    // get possible to unblock
    auto const to_unblock = ( task_thread_t* )( ( uintptr_t )current->data );
    // go to next
    current = current->next;
    // handle different process => skip it
    if ( to_unblock->process->id != proc->id ) {
      continue;
    }
    // try to unblock
    task_thread_unblock( to_unblock, necessary_thread_state, necessary_thread_data );
    // return process id
    return to_unblock->process->id;
  }
  // fallback return
  return 0;
}
