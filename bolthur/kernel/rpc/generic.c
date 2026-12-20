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

#include "../lib/string.h"
#include "../lib/stdlib.h"
#include "../mm/phys.h"
#include "../mm/virt.h"
#include "pool.h"
#include "backup.h"
#include "data.h"
#include "queue.h"
#include "generic.h"

#include "../debug/debug.h"
#include "../lib/inttypes.h"

#if defined( PRINT_RPC )
  #include "../debug/debug.h"
  #include "../lib/inttypes.h"
#endif

static avl_tree_t* origin_tree = nullptr;

/**
 * @fn int32_t compare_callback(const avl_node_t*, const avl_node_t*)
 * @brief Compare callback
 *
 * @param a
 * @param b
 * @return
 */
static int32_t compare_callback( const avl_node_t* a, const avl_node_t* b ) {
  // get blocks
  auto const block_a = RPC_GET_ORIGIN_SOURCE( a );
  auto const block_b = RPC_GET_ORIGIN_SOURCE( b );
  // -1 if address of a->type is greater than address of b->type
  if ( block_a->rpc_id > block_b->rpc_id ) {
    return -1;
  // 1 if address of b->type is greater than address of a->type
  } else if ( block_b->rpc_id > block_a->rpc_id ) {
    return 1;
  }
  // equal => return 0
  return 0;
}

/**
 * @fn int32_t lookup_callback(const avl_node_t*, const void*)
 * @brief Lookup callback helper
 *
 * @param a
 * @param b
 * @return
 */
static int32_t lookup_callback(
  const avl_node_t* a,
  const uint64_t b
) {
  const rpc_origin_source_t* block = RPC_GET_ORIGIN_SOURCE( a );
  // -1 if address of a->data is greater than address of b->data
  if ( block->rpc_id > b) {
    return -1;
  }
  // 1 if address of b->data is greater than address of a->data
  if ( b > block->rpc_id ) {
    return 1;
  }
  // equal => return 0
  return 0;
}

#if defined ( PRINT_RPC )
  /**
   * @fn void print_callback(avl_node_t*)
   * @brief Callback used for printing avl tree
   * @param node node to print
   */
  static void print_callback( avl_node_t* node ) {
    const rpc_origin_source_t* block = RPC_GET_ORIGIN_SOURCE( node );
    printf( "(rpc_id: %zu, origin_rpc_id: %zu, type: %zu)\r\n",
      block->rpc_id, block->origin_rpc_id, block->type );
  }
#endif

/**
 * @fn void cleanup_callback(avl_node_t*)
 * @brief Cleanup callback helper
 *
 * @param a
 */
static void cleanup_callback( avl_node_t* a ) {
  // get block from node
  auto const block = RPC_GET_ORIGIN_SOURCE( a );
  // debug output
  #if defined( PRINT_RPC )
    DEBUG_OUTPUT( "removing block %p!\r\n", block )
  #endif
  // free block
  free( block );
}

/**
 * @fn rpc_origin_source_t rpc_generic_source_info*(size_t)
 * @brief Helper to get origin source information data
 *
 * @param id
 * @return
 */
rpc_origin_source_t* rpc_generic_source_info( const uint64_t id ) {
  // try to find node by data
  avl_node_t* node = avl_find_by_data( origin_tree, id );
  if ( ! node ) {
    // debug output
    #if defined( PRINT_RPC )
      DEBUG_OUTPUT( "origin information for id %zu not found!\r\n", id )
    #endif
    // return nullptr
    return nullptr;
  }
  // return block
  return RPC_GET_ORIGIN_SOURCE( node );
}

/**
 * @fn void rpc_generic_remove_source_info(rpc_origin_source_t*)
 * @brief Helper to remove source info from tree
 *
 * @param info
 */
void rpc_generic_destroy_source_info( rpc_origin_source_t* info ) {
  if ( ! info || ! info->rpc_id ) {
    // debug output
    #if defined( PRINT_RPC )
      DEBUG_OUTPUT( "Invalid info or rpc id!\r\n" )
    #endif
    // early exit
    return;
  }
  // debug output
  #if defined( PRINT_RPC )
    DEBUG_OUTPUT( "Trying to remove source info %zu!\r\n", info->rpc_id )
    avl_print( origin_tree, nullptr );
  #endif
  // remove from tree
  avl_remove_by_node( origin_tree, &info->node );
  #if defined( PRINT_RPC )
    DEBUG_OUTPUT( "DUMPING ORIGIN TREE AFTER REMOVAL!\r\n" )
    avl_print( origin_tree, print_callback );
  #endif
  // free info
  free( info );
}

/**
 * @fn size_t rpc_generic_setup_mailbox(task_process_t*)
 * @brief Helper to set up mailbox
 * @param proc
 *
 * @return 0 on success
 */
bool rpc_generic_setup_mailbox( task_process_t* proc ) {
  #if defined( PRINT_RPC )
    DEBUG_OUTPUT( "proc->rpc_mailbox = %#"PRIx64", proc->rpc_mailbox_virt = %#"PRIxPTR", id = %d!\r\n", proc->rpc_mailbox, proc->rpc_mailbox_virt, proc->id )
  #endif
  // allocate mailbox if not allocated
  if ( ! proc->rpc_mailbox ) {
    // allocate mailbox
    proc->rpc_mailbox = phys_find_free_page_range_random( MAILBOX_SIZE, PHYS_MEMORY_TYPE_NORMAL );
    // handle allocation failed
    if ( ! proc->rpc_mailbox ) {
      // debug output
      #if defined( PRINT_RPC )
        DEBUG_OUTPUT( "No space for mailbox found!\r\n" )
      #endif
      // reset rpc_mailbox
      proc->rpc_mailbox = nullptr;
      // return failure
      return false;
    }
    // map page temporarily
    const uintptr_t tmp_map = virt_map_temporary_range( proc->rpc_mailbox, MAILBOX_SIZE );
    if ( 0 == tmp_map ) {
      // free mailbox again
      phys_free_page_range_random( proc->rpc_mailbox, MAILBOX_SIZE );
      // reset rpc_mailbox
      free( proc->rpc_mailbox );
      proc->rpc_mailbox = nullptr;
      // debug output
      #if defined( PRINT_RPC )
        DEBUG_OUTPUT( "map temporary failed!\r\n" )
      #endif
      // return error
      return false;
    }
    // clear memory
    memset( ( void* )tmp_map, 0, MAILBOX_SIZE );
    // unmap again
    virt_unmap_temporary( tmp_map, MAILBOX_SIZE );
    // set address
    const uintptr_t tmp_addr = ROUND_UP_TO_FULL_PAGE( task_thread_current_thread->entry );
    // find free space
    proc->rpc_mailbox_virt = virt_find_free_page_range( proc->virtual_context, MAILBOX_SIZE, tmp_addr );
    proc->rpc_mailbox_size = MAILBOX_SIZE;
    // handle no address found
    if ( ! proc->rpc_mailbox_virt ) {
      // free mailbox again
      phys_free_page_range_random( proc->rpc_mailbox, MAILBOX_SIZE );
      // reset rpc_mailbox
      free( proc->rpc_mailbox );
      proc->rpc_mailbox = nullptr;
      // debug output
      #if defined( PRINT_RPC )
        DEBUG_OUTPUT( "No start address found!\r\n" )
      #endif
      return false;
    }
    // mapping flags and type
    constexpr uint32_t map_flag = VIRT_PAGE_TYPE_READ | VIRT_PAGE_TYPE_WRITE;
    constexpr virt_memory_type_t map_type = VIRT_MEMORY_TYPE_NORMAL;
    // debug output
    #if defined( PRINT_RPC )
      DEBUG_OUTPUT(
        "mapping %#"PRIx64" to address %#"PRIxPTR
        " with type %d, flag %"PRIu32" and len %x for process %d\r\n",
        proc->rpc_mailbox,
        proc->rpc_mailbox_virt,
        map_type,
        map_flag,
        MAILBOX_SIZE,
        proc->id
      )
    #endif
    // map address into context
    if ( ! virt_map_address_range(
      proc->virtual_context,
      proc->rpc_mailbox_virt,
      proc->rpc_mailbox,
      MAILBOX_SIZE,
      map_type,
      map_flag
    ) ) {
      // free mailbox again
      phys_free_page_range_random( proc->rpc_mailbox, MAILBOX_SIZE );
      // reset rpc_mailbox
      free( proc->rpc_mailbox );
      proc->rpc_mailbox = nullptr;
      proc->rpc_mailbox_virt = 0;
      // debug output
      #if defined( PRINT_RPC )
        DEBUG_OUTPUT( "Error during map of address!\r\n" )
      #endif
      return false;
    }
  }
  // return success
  return true;
}

/**
 * @fn void destroy_mailbox(task_process_t*)
 * @brief Wrapper to destroy possible mailbox
 *
 * @param proc
 */
void rpc_generic_destroy_mailbox( task_process_t* proc ) {
  // unmap virtual
  if ( proc->rpc_mailbox_virt ) {
    // unmap
    virt_unmap_address_range( proc->virtual_context, proc->rpc_mailbox_virt, proc->rpc_mailbox_size, false );
    // reset virtual address
    proc->rpc_mailbox_virt = 0;
  }
  // handle physical
  if ( proc->rpc_mailbox ) {
    // free up physical page
    phys_free_page_range_random( proc->rpc_mailbox, proc->rpc_mailbox_size );
    // reset physical page
    proc->rpc_mailbox = nullptr;
  }
}

/**
 * @fn rpc_backup_t* rpc_generic_raise(task_thread_t*, task_process_t*, const size_t, void*, size_t, task_thread_t*, const bool, const uint64_t, const bool, const bool, const bool, const void*)
 * @brief Raise a rpc in target from source
 * @param source
 * @param target
 * @param type
 * @param data
 * @param length
 * @param target_thread
 * @param sync
 * @param origin_data_id
 * @param disable_data
 * @param is_interrupt
 * @param is_timer
 * @param context
 * @return
 */
rpc_backup_t* rpc_generic_raise(
  task_thread_t* source,
  task_process_t* target,
  const size_t type,
  void* data,
  const size_t length,
  task_thread_t* target_thread,
  const bool sync,
  const uint64_t origin_data_id,
  const bool disable_data,
  const bool is_interrupt,
  const bool is_timer,
  const void* context
) {
  // debug output
  #if defined( PRINT_RPC )
    DEBUG_OUTPUT(
      "rpc_raise( %p, %p, %p, %#zx, %p )\r\n",
      source, target, data, length, target_thread
    )
  #endif
  // backup necessary stuff
  rpc_backup_t* backup = rpc_backup_create(
    source,
    target,
    type,
    data,
    length,
    target_thread,
    sync,
    origin_data_id,
    disable_data,
    is_interrupt,
    is_timer,
    context
  );
  if ( ! backup ) {
    // debug output
    #if defined( PRINT_RPC )
      DEBUG_OUTPUT( "Error while creating backup for target %d\r\n", target->id )
    #endif
    // skip if backup could not be created
    return nullptr;
  }
  // allocate new structure for tree
  if ( backup->data_id ) {
    rpc_origin_source_t* rpc_info = malloc( sizeof( *rpc_info ) );
    if ( ! rpc_info ) {
      // debug output
      #if defined( PRINT_RPC )
        DEBUG_OUTPUT( "Error while allocating rpc info object\r\n" )
      #endif
      // remove from list with cleanup
      list_remove_data( backup->thread->process->rpc_queue, ( uintptr_t )backup, true );
      return nullptr;
    }
    // prepare structure
    rpc_info->source_process = source->process->id;
    rpc_info->rpc_id = backup->data_id;
    rpc_info->origin_rpc_id = origin_data_id;
    rpc_info->sync = sync;
    rpc_info->type = type;
    // prepare node
    avl_prepare_node( &rpc_info->node, backup->data_id );
    // add to tree
    if ( ! avl_insert_by_node( origin_tree, &rpc_info->node ) ) {
      // debug output
      #if defined( PRINT_RPC )
        DEBUG_OUTPUT( "Error while adding information to origin tree\r\n" )
      #endif
      free( rpc_info );
      // remove from list with cleanup
      list_remove_data( backup->thread->process->rpc_queue, ( uintptr_t )backup, true );
      return nullptr;
    }
  }
  // prepare thread
  if ( ! rpc_generic_prepare_invoke( backup, context ) ) {
    // debug output
    #if defined( PRINT_RPC )
      DEBUG_OUTPUT( "Error while preparing target %d\r\n", target->id )
    #endif
    // remove from list with cleanup
    list_remove_data( backup->thread->process->rpc_queue, ( uintptr_t )backup, true );
    // skip if error occurred during rpc invoke
    return nullptr;
  }
  // return created backup
  return backup;
}

/**
 * @fn bool rpc_generic_init(void)
 * @brief Setup necessary stuff for rpc handling
 *
 * @return
 */
bool rpc_generic_init( void ) {
  // setup rpc pool
  rpc_pool_setup();
  // create tree for origin source handling
  origin_tree = avl_create_tree(
    compare_callback,
    lookup_callback,
    cleanup_callback
  );
  // return tree as bool
  return origin_tree;
}

/**
 * @fn bool rpc_generic_setup(task_process_t*)
 * @brief Setup rpc queue
 *
 * @param proc
 * @return
 */
bool rpc_generic_setup( task_process_t* proc ) {
  if ( ! rpc_queue_setup( proc ) ) {
    rpc_generic_destroy( proc );
    return false;
  }
  if ( ! rpc_generic_setup_mailbox( proc ) ) {
    rpc_generic_destroy( proc );
    return false;
  }
  return true;
}

/**
 * @fn bool rpc_generic_ready(task_process_t*)
 * @brief Check if process is rpc ready
 *
 * @param proc
 * @return
 */
bool rpc_generic_ready( task_process_t* proc ) {
  return rpc_data_queue_ready( proc )
    && rpc_queue_ready( proc )
    && proc->rpc_handler
    && proc->rpc_ready;
}

/**
 * @fn void rpc_generic_destroy(task_process_t*)
 * @brief Destroy rpc queue
 *
 * @param proc
 */
void rpc_generic_destroy( task_process_t* proc ) {
  rpc_queue_destroy( proc );
  rpc_generic_destroy_mailbox( proc );
}
