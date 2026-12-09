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

#include <stddef.h>
#include "../../../../../lib/string.h"
#include "../../../../../lib/stdlib.h"
#include "../../../../../lib/assert.h"
#include "../../../../../panic.h"
#include "../../../../../cache.h"
#include "../../../../../entry.h"
#if defined( PRINT_MM_VIRT )
  #include "../../../../../lib/inttypes.h"
  #include "../../../../../debug/debug.h"
#endif
#include "../../../barrier.h"
#include "../../../cache.h"
#include "../../../../../mm/phys.h"
#include "../../../mm/virt/short.h"
#include "short.h"
#include "../../../../../mm/virt.h"
#include "../../../../../mm/shared.h"

#include "../../register/sctlr.h"
#include "../../register/ttbcr.h"
#include "../../register/dacr.h"

/**
 * @brief Temporary space start for short format
 */
#define TEMPORARY_SPACE_START 0xF1000000

/**
 * @brief Temporary space size for short format
 */
#define TEMPORARY_SPACE_SIZE 0xFFFFFF

/**
 * @brief temporary area bitmap
 */
static uint32_t* temporary_map_bitmap = nullptr;

/**
 * @brief Size of the temporary map bitmap
 */
static uint32_t temporary_map_bitmap_size = 0;

/**
 * @brief Initial context
 */
static sd_context_total_t initial_context
  __bootstrap_data __aligned( SD_TTBR_ALIGNMENT_4G );

/**
 * @fn void v7_short_startup_setup()
 * @brief Method to setup short descriptor paging
 */
__bootstrap void v7_short_startup_setup( void ) {
  uint32_t x;
  ttbcr_t ttbcr;

  for ( x = 0; x < 4096; x++ ) {
    initial_context.raw[ x ] = 0;
  }

  // determine max
  uintptr_t max = VIRT_2_PHYS( &__kernel_end );
  ROUND_UP_TO_FULL_SECTION( max )
  // shift max
  max >>= 20;
  // minimum is 1
  if ( 0 == max ) {
    max = 1;
  }

  // map all memory
  for ( x = 0; x < max; x++ ) {
    v7_short_startup_map( x << 20, x << 20 );
    if ( KERNEL_OFFSET ) {
      v7_short_startup_map( x << 20, ( x + ( KERNEL_OFFSET >> 20 ) ) << 20 );
    }
  }

  // Copy page table address to cp15
  __asm__ __volatile__(
    "mcr p15, 0, %0, c2, c0, 0"
    : : "r" ( initial_context.raw )
    : "memory"
  );
  // Set the access control to all-supervisor
  __asm__ __volatile__( "mcr p15, 0, %0, c3, c0, 0" : : "r" ( ~0 ) );

  // read ttbcr register
  __asm__ __volatile__(
    "mrc p15, 0, %0, c2, c0, 2"
    : "=r" ( ttbcr.raw )
    : : "cc"
  );
  // set split to no split
  ttbcr.sd.ttbr_split = SD_TTBCR_N_TTBR0_4G;
  ttbcr.sd.large_physical_address_extension = 0;
  // push back value with ttbcr
  __asm__ __volatile__(
    "mcr p15, 0, %0, c2, c0, 2"
    : : "r" ( ttbcr.raw )
    : "cc"
  );
}

/**
 * @fn void v7_short_startup_map(uintptr_t, uintptr_t)
 * @brief Method to perform map
 *
 * @param phys physical address
 * @param virt virtual address
 */
__bootstrap void v7_short_startup_map( const uintptr_t phys, const uintptr_t virt ) {
  const uint32_t x = virt >> 20;
  const uint32_t y = phys >> 20;
  initial_context.section[ x ].data.type = SD_TTBR_TYPE_SECTION;
  initial_context.section[ x ].data.execute_never = 0;
  initial_context.section[ x ].data.access_permission_0 = SD_MAC_APX0_PRIVILEGED_RW;
  initial_context.section[ x ].data.frame = y & 0xFFF;
}

/**
 * @fn void v7_short_startup_enable(void)
 * @brief Method to enable initial virtual memory
 */
__bootstrap void v7_short_startup_enable( void ) {
  sctlr_t reg;
  // Get content from control register
  __asm__ __volatile__( "mrc p15, 0, %0, c1, c0, 0" : "=r" ( reg.raw ) : : "cc" );
  // enable mmu by setting bit 0
  reg.data.mmu = 1;
  // push back value with mmu enabled bit set
  __asm__ __volatile__( "mcr p15, 0, %0, c1, c0, 0" : : "r" ( reg.raw ) : "cc" );
}

/**
 * @fn void v7_short_startup_flush(void)
 * @brief Startup flush context
 */
__bootstrap void v7_short_startup_flush( void ) {
  ttbcr_t ttbcr;

  // read ttbcr register
  __asm__ __volatile__( "mrc p15, 0, %0, c2, c0, 2" : "=r" ( ttbcr.raw ) : : "cc" );
  // set split to use ttbr1 and ttbr2 as it will be used later on
  ttbcr.sd.ttbr_split = SD_TTBCR_N_TTBR0_4G;
  ttbcr.sd.large_physical_address_extension = 0;
  // push back value with ttbcr
  __asm__ __volatile__( "mcr p15, 0, %0, c2, c0, 2" : : "r" ( ttbcr.raw ) : "cc" );

  // invalidate instruction cache
  __asm__ __volatile__( "mcr p15, 0, %0, c7, c5, 0" : : "r" ( 0 ) : "memory" );
  // invalidate entire tlb
  __asm__ __volatile__( "mcr p15, 0, %0, c8, c7, 0" : : "r" ( 0 ) );
  // instruction synchronization barrier
  __asm__( "isb" ::: "memory" );
  // data synchronization barrier
  __asm__( "dsb" ::: "memory" );
}

/**
 * @fn uintptr_t map_temporary(uintptr_t, size_t)
 * @brief Map physical space to temporary
 *
 * @param start physical start address
 * @param size size to map
 * @return mapped address
 */
static uintptr_t map_temporary( uintptr_t start, size_t size ) {
  // determine offset and subtract start
  uintptr_t offset = start % PAGE_SIZE;
  start -= offset;
  size += offset;
  // find free space to map
  uint32_t page_amount = ( uint32_t )( ( size + PAGE_SIZE - 1 ) / PAGE_SIZE );
  uint32_t found_amount = 0;
  uintptr_t start_address = 0;
  bool stop = false;
  // stop here if not initialized
  if ( true != virt_init_get() ) {
    // map initially
    for ( size_t i = start; i < start + size; i += PAGE_SIZE ) {
      virt_startup_map( i, i );
    }
    // return start address
    return start;
  }
  constexpr uint32_t table_idx_offset = SD_VIRTUAL_TABLE_INDEX( TEMPORARY_SPACE_START );
  // minimum: 1 page
  if ( 1 > page_amount ) {
    page_amount++;
  }
  // debug output
  #if defined( PRINT_MM_VIRT )
    DEBUG_OUTPUT(
      "start = %#"PRIxPTR", page_amount = %"PRIu32", offset = %#"PRIxPTR"\r\n",
      start,
      page_amount,
      offset
    )
  #endif
  // Find free area
  for ( size_t tmb_idx = 0; tmb_idx < temporary_map_bitmap_size && !stop; tmb_idx++ ) {
    // skip completely used entries
    if ( VIRT_ALL_PAGES_OF_INDEX_USED == temporary_map_bitmap[ tmb_idx ] ) {
      continue;
    }
    // loop through bits per entry
    for ( size_t tmb_offset = 0; tmb_offset < PAGE_PER_ENTRY && !stop; tmb_offset++ ) {
      // not free? => reset counter and continue
      if ( temporary_map_bitmap[ tmb_idx ] & ( uint32_t )( 1U << tmb_offset ) ) {
        found_amount = 0;
        start_address = 0;
        continue;
      }
      // set address if found is 0
      if ( 0 == found_amount ) {
        start_address = TEMPORARY_SPACE_START + ( tmb_idx * PAGE_SIZE * PAGE_PER_ENTRY + tmb_offset * PAGE_SIZE );
      }
      // increase found amount
      found_amount += 1;
      // reached necessary amount? => stop loop
      if ( found_amount == page_amount ) {
        stop = true;
      }
    }
  }
  // check found address
  if ( 0 == start_address ) {
    return start_address;
  }
  // debug output
  #if defined( PRINT_MM_VIRT )
    DEBUG_OUTPUT( "Found virtual address %#"PRIxPTR"\r\n", start_address )
  #endif
  // cache start address
  const uintptr_t original_start = start;
  // map amount of pages
  for ( uint32_t i = 0; i < page_amount; ++i ) {
    const uintptr_t addr = start_address + i * PAGE_SIZE;
    // map it
    uint32_t table_idx = SD_VIRTUAL_TABLE_INDEX( addr ) - table_idx_offset;
    uint32_t page_idx = SD_VIRTUAL_PAGE_INDEX( addr );
    // debug output
    #if defined( PRINT_MM_VIRT )
      DEBUG_OUTPUT( "table_idx = %"PRIu32", page_idx = %"PRIu32"\r\n",
        table_idx, page_idx )
    #endif
    // get table
    auto tbl = ( sd_page_table_t* )( TEMPORARY_SPACE_START + table_idx * SD_TBL_SIZE );
    // debug output
    #if defined( PRINT_MM_VIRT )
      DEBUG_OUTPUT( "tbl = %p\r\n", tbl )
    #endif
    // map it non cacheable
    tbl->page[ page_idx ].raw = start & 0xFFFFF000;
    // set attributes
    tbl->page[ page_idx ].data.type = SD_TBL_SMALL_PAGE;
    tbl->page[ page_idx ].data.bufferable = 1;
    tbl->page[ page_idx ].data.cacheable = 1;
    tbl->page[ page_idx ].data.tex = 1;
    tbl->page[ page_idx ].data.access_permission_0 = SD_MAC_APX0_PRIVILEGED_RW;
    tbl->page[ page_idx ].data.execute_never = 1;
    // clean cache
    cache_clean_mva( ( uintptr_t )&tbl->page[ page_idx ], sizeof( tbl->page[ page_idx ] ) );
    // mark as used
    const uintptr_t tmb_frame = ( addr - TEMPORARY_SPACE_START ) / PAGE_SIZE;
    const uint32_t tmb_index = PAGE_INDEX( tmb_frame );
    const uint32_t tmb_offset = PAGE_OFFSET( tmb_frame );
    temporary_map_bitmap[ tmb_index ] |= 1U << tmb_offset;
    // increase physical address
    start += PAGE_SIZE;
  }
  // flush address
  virt_flush_address( virt_current_kernel_context, start_address, page_amount * PAGE_SIZE );
  // debug output
  #if defined( PRINT_MM_VIRT )
    DEBUG_OUTPUT( "ret = %#"PRIxPTR"\r\n", start_address + offset )
  #endif
  // check translation walk
  uint32_t par = 0;
  __asm__ __volatile__(
    "mcr p15, 0, %1, c7, c8, 0\n\t" // ATS1CPR: Privileged Read Translation
    "isb\n\t"
    "mrc p15, 0, %0, c7, c4, 0\n\t" // Read PAR
    : "=r"( par ) : "r"( start_address ) : "memory"
  );
  assert( ( par & 1 ) == 0 ); // assert no fault
  uint64_t test_phys = par & 0xFFFFF000;
  assert( test_phys == original_start ); // assert correct mapping
  // return address with offset
  return start_address + offset;
}

/**
 * @fn void unmap_temporary(uintptr_t, size_t)
 * @brief Helper to unmap temporary
 *
 * @param addr address to unmap
 * @param size size
 */
static void unmap_temporary( uintptr_t addr, size_t size ) {
  // determine offset and subtract start
  const size_t offset = addr % PAGE_SIZE;
  addr -= offset;
  size += offset;
  uint32_t page_amount = ( uint32_t )( ( size + PAGE_SIZE - 1 ) / PAGE_SIZE );
  // stop here if not initialized
  if ( true != virt_init_get() ) {
    return;
  }
  if ( 1 > page_amount ) {
    ++page_amount;
  }
  // determine table index offset
  uint32_t table_idx_offset = SD_VIRTUAL_TABLE_INDEX( TEMPORARY_SPACE_START );
  // debug output
  #if defined( PRINT_MM_VIRT )
    DEBUG_OUTPUT(
      "page_amount = %"PRIu32" - table_idx_offset = %"PRIu32"\r\n",
      page_amount,
      table_idx_offset
    )
  #endif
  // calculate end
  uintptr_t end = addr + page_amount * PAGE_SIZE;
  const uintptr_t start_address = addr;
  // debug output
  #if defined( PRINT_MM_VIRT )
    DEBUG_OUTPUT( "end = %#"PRIxPTR"\r\n", end )
  #endif
  // invalidate data cache
  cache_clean_invalidate_mva( start_address, page_amount * PAGE_SIZE );
  // loop and unmap
  while ( addr < end ) {
    const uint32_t table_idx = SD_VIRTUAL_TABLE_INDEX( addr ) - table_idx_offset;
    const uint32_t page_idx = SD_VIRTUAL_PAGE_INDEX( addr );
    // get table
    auto const tbl = ( sd_page_table_t* )( TEMPORARY_SPACE_START + table_idx * SD_TBL_SIZE );
    // unmap
    tbl->page[ page_idx ].raw = 0;
    // clean cache
    cache_clean_mva( ( uintptr_t )&tbl->page[ page_idx ], sizeof( tbl->page[ page_idx ] ) );
    // mark as unused
    const uintptr_t tmb_frame = ( addr - TEMPORARY_SPACE_START ) / PAGE_SIZE;
    const uint32_t tmb_index = PAGE_INDEX( tmb_frame );
    const uint32_t tmb_offset = PAGE_OFFSET( tmb_frame );
    temporary_map_bitmap[ tmb_index ] &= ~( 1U << tmb_offset );
    // next page size
    addr += PAGE_SIZE;
  }
  // flush address
  virt_flush_address( virt_current_kernel_context, start_address, page_amount * PAGE_SIZE );
}

/**
 * @fn uint64_t get_temporary_mapping(uintptr_t)
 * @brief Helper to get temporary mapping
 *
 * @param addr address to get mapping of
 * @return
 */
static uint64_t get_temporary_mapping( uintptr_t addr ) {
  // determine offset and subtract it from address
  const size_t offset = addr % PAGE_SIZE;
  addr = addr - offset;
  // stop here if not initialized
  if ( true != virt_init_get() ) {
    return INVALID_ADDRESS;
  }
  // determine table index offset
  uint32_t table_idx_offset = SD_VIRTUAL_TABLE_INDEX( TEMPORARY_SPACE_START );
  // debug output
  #if defined( PRINT_MM_VIRT )
    DEBUG_OUTPUT( "table_idx_offset = %"PRIu32"\r\n", table_idx_offset )
  #endif
  // get table and page index
  const uint32_t table_idx = SD_VIRTUAL_TABLE_INDEX( addr ) - table_idx_offset;
  const uint32_t page_idx = SD_VIRTUAL_PAGE_INDEX( addr );
  // get table
  auto const tbl = ( sd_page_table_t* )( TEMPORARY_SPACE_START + table_idx * SD_TBL_SIZE );
  // debug output
  #if defined( PRINT_MM_VIRT )
    DEBUG_OUTPUT( "tbl = %p\r\n", tbl )
  #endif
  // return set page
  return tbl->page[ page_idx ].raw & 0xFFFFF000;
}

/**
 * @fn uintptr_t get_new_table(uintptr_t)
 * @brief Method to get new table or free one if passed
 *
 * @param table 0 = new table, everything else = table to free
 * @return address of new table or 0
 */
static uintptr_t get_new_table( uintptr_t table ) {
  // static address and remaining amount
  static uintptr_t* addr = nullptr;
  static size_t max_addr;
  static size_t free_addr;

  // handle free
  if ( 0 != table ) {
    // extend
    if ( max_addr == free_addr ) {
      // extend another space of x tables
      max_addr *= 2;
      // reserve space for enlarged array
      uintptr_t* tmp = malloc( sizeof( uintptr_t ) * max_addr );
      // handle error
      if ( ! tmp ) {
        PANIC( "Reserve space for free addresses failed!\r\n" )
        // stupid hack to silence false positive from cppcheck
        return 0;
      }
      // clear
      memset( tmp, 0, sizeof( uintptr_t ) * max_addr );
      // copy over data
      for ( size_t i = 0; i < max_addr / 2; i++ ) {
        tmp[ i ] = addr[ i ];
      }
      // free addr and overwrite with tmp
      free( addr );
      addr = tmp;
    }
    if ( ! addr ) {
      PANIC( "No address container existing!\r\n" )
      // stupid hack to silence false positive from cppcheck
      return 0;
    }
    // debug output
    #if defined( PRINT_MM_VIRT )
      DEBUG_OUTPUT( "free_addr = %zu - max_addr = %zu\r\n", free_addr, max_addr )
    #endif
    // add entry to list
    addr[ free_addr++ ] = table;
    // debug output
    #if defined( PRINT_MM_VIRT )
      for ( size_t i = 0; i < max_addr; i++ ) {
        DEBUG_OUTPUT( " addr[ %zu ] = %#"PRIxPTR"\r\n", i,  addr[ i ] )
      }
    #endif
    // return here
    return 0;
  }

  if ( ! free_addr || ! addr ) {
    // reserve page
    uint64_t phys = phys_find_free_page( SD_TBL_SIZE, PHYS_MEMORY_TYPE_NORMAL );
    // handle error
    if ( INVALID_ADDRESS == phys ) {
      return 0;
    }
    uintptr_t new_tables = ( uintptr_t )phys;
    // map temporarily
    uintptr_t tmp = virt_map_temporary( new_tables, PAGE_SIZE );
    // handle error
    if ( 0 == tmp ) {
      phys_free_page( new_tables );
      return 0;
    }
    // overwrite page with zero
    memset( ( void* )tmp, 0, PAGE_SIZE );
    // unmap page again
    virt_unmap_temporary( tmp, PAGE_SIZE );

    // reserve addr
    if ( ! addr ) {
      max_addr = PAGE_SIZE / SD_TBL_SIZE;
      // create handling array for free tables
      addr = malloc( sizeof( uintptr_t ) * max_addr );
      if ( ! addr ) {
        phys_free_page( new_tables );
        return 0;
      }
      // clear area
      memset( addr, 0, sizeof( uintptr_t ) * max_addr );
    }
    // populate array
    for ( size_t idx = 0; idx < ( PAGE_SIZE / SD_TBL_SIZE ); idx++ ) {
      addr[ idx ] = new_tables + ( idx * SD_TBL_SIZE );
      free_addr++;
    }
  }

  // use first address as return
  uintptr_t r = addr[ 0 ];
  // move all entries one row up
  for ( size_t idx = 1; idx < max_addr; idx++ ) {
    addr[ idx - 1 ] = addr[ idx ];
  }
  // decrement free_addr counter
  free_addr--;
  // debug output
  #if defined( PRINT_MM_VIRT )
    DEBUG_OUTPUT( "free_addr = %zu - max_addr = %zu\r\n", free_addr, max_addr )
    DEBUG_OUTPUT( "r = %#"PRIxPTR"\r\n", r )
  #endif
  // return address
  return r;
}

/**
 * @fn uint64_t v7_short_create_table(virt_context_t*, uintptr_t, uint64_t)
 * @brief Internal v7 short descriptor create table function
 *
 * @param ctx context to create table for
 * @param addr address the table is necessary for
 * @param table page table address
 * @return address of created and prepared table
 */
uint64_t v7_short_create_table(
  virt_context_t* ctx,
  uintptr_t addr,
  uint64_t table
) {
  // get table idx
  uint32_t table_idx = SD_VIRTUAL_TABLE_INDEX( addr );

  // debug output
  #if defined( PRINT_MM_VIRT )
    DEBUG_OUTPUT( "create short table for address %#"PRIxPTR"\r\n", addr )
  #endif

  // kernel context
  if ( VIRT_CONTEXT_TYPE_KERNEL == ctx->type ) {
    // get context
    sd_context_total_t* context = ( sd_context_total_t* )virt_map_temporary(
      ( uintptr_t )ctx->context, SD_TTBR_SIZE_4G
    );
    if ( ! context ) {
      return 0;
    }

    // check for already existing
    if ( 0 != context->table[ table_idx ].raw ) {
      // debug output
      #if defined( PRINT_MM_VIRT )
        DEBUG_OUTPUT(
          "context->table[ %"PRIu32" ].data.raw = %#"PRIx32"\r\n",
          table_idx,
          context->table[ table_idx ].raw
        )
      #endif

      // return object
      uintptr_t ret = context->table[ table_idx ].raw & 0xFFFFFC00;

      // unmap temporary
      virt_unmap_temporary( ( uintptr_t )context, SD_TTBR_SIZE_4G );

      // return table address
      return ret;
    }

    // create table if necessary
    uintptr_t tbl = ( uintptr_t )table;
    if ( 0 == tbl ) {
      // try to get new table
      tbl = get_new_table( 0 );
      // handle error
      if ( 0 == tbl ) {
        virt_unmap_temporary( ( uintptr_t )context, SD_TTBR_SIZE_4G );
        return 0;
      }
    }

    // debug output
    #if defined( PRINT_MM_VIRT )
      DEBUG_OUTPUT(
        "created kernel table physical address = %#"PRIxPTR"\r\n",
        tbl
      )
      DEBUG_OUTPUT( "table_idx = %"PRIu32"\r\n", table_idx )
    #endif

    // add table to context
    context->table[ table_idx ].raw = ( uint32_t )tbl & 0xFFFFFC00;

    // set necessary attributes
    context->table[ table_idx ].data.type = SD_TTBR_TYPE_PAGE_TABLE;
    context->table[ table_idx ].data.non_secure = 0;

    // debug output
    #if defined( PRINT_MM_VIRT )
      DEBUG_OUTPUT(
        "context->table[ %"PRIu32" ].data.raw = %#"PRIx32"\r\n",
        table_idx,
        context->table[ table_idx ].raw
      )
    #endif

    // unmap temporary
    virt_unmap_temporary( ( uintptr_t )context, SD_TTBR_SIZE_4G );

    // return created table
    return tbl;
  }

  // user context
  if ( VIRT_CONTEXT_TYPE_USER == ctx->type ) {
    // get context
    sd_context_half_t* context = ( sd_context_half_t* )virt_map_temporary(
      ( uintptr_t )ctx->context, SD_TTBR_SIZE_2G
    );
    // handle error
    if ( ! context ) {
      return 0;
    }

    // check for already existing
    if ( 0 != context->table[ table_idx ].raw ) {
      // debug output
      #if defined( PRINT_MM_VIRT )
        DEBUG_OUTPUT(
          "context->table[ %"PRIu32" ].data.raw = %#"PRIx32"\r\n",
          table_idx,
          context->table[ table_idx ].raw
        )
      #endif

      // return object
      uintptr_t ret = context->table[ table_idx ].raw  & 0xFFFFFC00;

      // unmap temporary
      virt_unmap_temporary( ( uintptr_t )context, SD_TTBR_SIZE_2G );

      // return table address
      return ret;
    }

    // create table if necessary
    uintptr_t tbl = ( uintptr_t )table;
    if ( 0 == tbl ) {
      tbl = get_new_table( 0 );
      // handle error
      if ( 0 == tbl ) {
        virt_unmap_temporary( ( uintptr_t )context, SD_TTBR_SIZE_2G );
        return 0;
      }
    }
    #if defined( PRINT_MM_VIRT )
      DEBUG_OUTPUT(
        "created user table physical address = %#"PRIxPTR"\r\n",
        tbl
      )
    #endif

    // add table to context
    context->table[ table_idx ].raw = ( uint32_t )tbl & 0xFFFFFC00;

    // set necessary attributes
    context->table[ table_idx ].data.type = SD_TTBR_TYPE_PAGE_TABLE;
    context->table[ table_idx ].data.non_secure = 1;

    // debug output
    #if defined( PRINT_MM_VIRT )
      DEBUG_OUTPUT(
        "context->table[ %"PRIu32" ].data.raw = %#"PRIx32"\r\n",
        table_idx,
        context->table[ table_idx ].raw
      )
    #endif

    // unmap temporary
    virt_unmap_temporary( ( uintptr_t )context, SD_TTBR_SIZE_2G );

    // return table address
    return tbl;
  }

  // invalid type => nullptr
  return 0;
}

/**
 * @fn bool v7_short_map(virt_context_t*, uintptr_t, uint64_t, virt_memory_type_t, uint32_t)
 * @brief Internal v7 short descriptor mapping function
 *
 * @param ctx pointer to page context
 * @param vaddr pointer to virtual address
 * @param paddr pointer to physical address
 * @param memory memory type
 * @param page page attributes
 * @return
 */
bool v7_short_map(
  virt_context_t* ctx,
  const uintptr_t vaddr,
  uint64_t paddr,
  const virt_memory_type_t memory,
  const uint32_t page
) {
  // get page index
  uint32_t page_idx = SD_VIRTUAL_PAGE_INDEX( vaddr );

  // get table for mapping
  auto table = ( sd_page_table_t* )( ( uintptr_t )v7_short_create_table( ctx, vaddr, 0 ) );
  // handle error
  if ( ! table ) {
    return false;
  }

  #if defined( PRINT_MM_VIRT )
    DEBUG_OUTPUT( "table: %p\r\n", table )
  #endif

  // map temporary
  table = ( sd_page_table_t* )virt_map_temporary( ( uintptr_t )table, SD_TBL_SIZE );
  // handle error
  if ( ! table ) {
    return false;
  }

  // debug output
  #if defined( PRINT_MM_VIRT )
    DEBUG_OUTPUT( "table: %p\r\n", table )
    DEBUG_OUTPUT(
      "table->page[ %"PRIu32" ].raw = %#"PRIx32"\r\n",
      page_idx,
      table->page[ page_idx ].raw
    )
  #endif

  // ensure not already mapped
  if ( 0 != table->page[ page_idx ].raw ) {
    virt_unmap_temporary( ( uintptr_t )table, SD_TBL_SIZE );
    return false;
  }

  // debug output
  #if defined( PRINT_MM_VIRT )
    DEBUG_OUTPUT( "page physical address = %#"PRIx64"\r\n", paddr )
  #endif

  // set page
  table->page[ page_idx ].raw = ( uint32_t )paddr & 0xFFFFF000;

  // set attributes
  table->page[ page_idx ].data.type = SD_TBL_SMALL_PAGE;
  // default is not executable
  table->page[ page_idx ].data.execute_never = 1;
  // executable
  if ( page & VIRT_PAGE_TYPE_EXECUTABLE ) {
    table->page[ page_idx ].data.execute_never = 0;
  }
  if ( page & VIRT_PAGE_TYPE_READ ) {
    table->page[ page_idx ].data.access_permission_0 =
      ( VIRT_CONTEXT_TYPE_KERNEL == ctx->type )
        ? SD_MAC_APX1_PRIVILEGED_RO
        : SD_MAC_APX1_FULL_RO;
    table->page[ page_idx ].data.access_permission_1 = 1;
  }
  if ( page & VIRT_PAGE_TYPE_WRITE ) {
    table->page[ page_idx ].data.access_permission_0 =
      ( VIRT_CONTEXT_TYPE_KERNEL == ctx->type )
        ? SD_MAC_APX0_PRIVILEGED_RW
        : SD_MAC_APX0_FULL_RW;
    table->page[ page_idx ].data.access_permission_1 = 0;
  }
  // set non global flag
  table->page[ page_idx ].data.not_global =
    ( VIRT_CONTEXT_TYPE_KERNEL == ctx->type )
      ? 0
      : 1;
  // handle memory types
  if (
    memory == VIRT_MEMORY_TYPE_DEVICE_STRONG
    || memory == VIRT_MEMORY_TYPE_DEVICE
  ) {
    // set cacheable and bufferable to 0
    table->page[ page_idx ].data.cacheable = 0;
    table->page[ page_idx ].data.bufferable = 0;
    // set tex depending on type
    table->page[ page_idx ].data.tex =
      memory == VIRT_MEMORY_TYPE_DEVICE_STRONG ? 0 : 2;
    // overwrite execute never
    table->page[ page_idx ].data.execute_never = 1;
  } else {
    // set cacheable and bufferable depending on type
    table->page[ page_idx ].data.cacheable =
      memory == VIRT_MEMORY_TYPE_NORMAL_NC ? 0 : 1;
    table->page[ page_idx ].data.bufferable =
      memory == VIRT_MEMORY_TYPE_NORMAL_NC ? 0 : 1;
    // set tex
    table->page[ page_idx ].data.tex =
      memory == VIRT_MEMORY_TYPE_NORMAL_NC ? 0 : 1;
  }
  // debug output
  #if defined( PRINT_MM_VIRT )
    DEBUG_OUTPUT( "flush context\r\n" )
  #endif
  // flush context if running
  virt_flush_address( ctx, vaddr, PAGE_SIZE );
  // debug output
  #if defined( PRINT_MM_VIRT )
    DEBUG_OUTPUT(
      "table->page[ %"PRIu32" ].raw = %#"PRIx32"\r\n",
      page_idx,
      table->page[ page_idx ].raw
    )
  #endif
  // unmap temporary
  virt_unmap_temporary( ( uintptr_t )table, SD_TBL_SIZE );

  const uintptr_t min = virt_get_context_min_address( ctx );
  const uintptr_t frame = ( vaddr - min ) / PAGE_SIZE;
  const uint32_t index = PAGE_INDEX( frame );
  const uint32_t offset = PAGE_OFFSET( frame );
  ctx->bitmap[ index ] |= ( 1U << offset );

  // return success
  return true;
}

/**
 * @fn bool v7_short_map_random(virt_context_t*, uintptr_t, virt_memory_type_t, uint32_t)
 * @brief Internal v7 short descriptor random mapping function
 *
 * @param ctx pointer to page context
 * @param vaddr pointer to virtual address
 * @param memory memory type
 * @param page page attributes
 * @return
 */
bool v7_short_map_random(
  virt_context_t* ctx,
  uintptr_t vaddr,
  virt_memory_type_t memory,
  uint32_t page
) {
  // get physical address
  uint64_t phys = phys_find_free_page( PAGE_SIZE, PHYS_MEMORY_TYPE_NORMAL );
  // handle error
  if ( INVALID_ADDRESS == phys ) {
    return false;
  }
  // map it
  return v7_short_map( ctx, vaddr, phys, memory, page );
}

/**
 * @fn uintptr_t v7_short_map_temporary(uint64_t, size_t)
 * @brief Map a physical address within temporary space
 *
 * @param paddr physical address
 * @param size size to map
 * @return
 */
uintptr_t v7_short_map_temporary( const uint64_t paddr, const size_t size ) {
  return map_temporary( ( uintptr_t )paddr, size );
}

/**
 * @fn uintptr_t v7_short_map_temporary_range(const uint64_t*, size_t)
 * @brief Map a physical address within temporary space ( works only with page aligned addresses )
 *
 * @param paddr physical address
 * @param size size to map
 * @return
 */
uintptr_t v7_short_map_temporary_range( const uint64_t* paddr, const size_t size ) {
  // find free space to map
  uint32_t page_amount = ( uint32_t )( size / PAGE_SIZE );
  uint32_t found_amount = 0;
  uintptr_t start_address = 0;
  bool stop = false;
  // stop here if not initialized
  if ( true != virt_init_get() ) {
    return 0;
  }
  // current table and table index offset
  constexpr uint32_t table_idx_offset = SD_VIRTUAL_TABLE_INDEX( TEMPORARY_SPACE_START );
  // minimum: 1 page
  if ( 1 > page_amount ) {
    page_amount++;
  }
  // find free area
  for ( size_t tmb_idx = 0; tmb_idx < temporary_map_bitmap_size && !stop; tmb_idx++ ) {
    // skip completely used entries
    if ( VIRT_ALL_PAGES_OF_INDEX_USED == temporary_map_bitmap[ tmb_idx ] ) {
      continue;
    }
    // loop through bits per entry
    for ( size_t tmb_offset = 0; tmb_offset < PAGE_PER_ENTRY && !stop; tmb_offset++ ) {
      // not free? => reset counter and continue
      if ( temporary_map_bitmap[ tmb_idx ] & ( uint32_t )( 1U << tmb_offset ) ) {
        found_amount = 0;
        start_address = 0;
        continue;
      }
      // set address if found is 0
      if ( 0 == found_amount ) {
        start_address = TEMPORARY_SPACE_START + ( tmb_idx * PAGE_SIZE * PAGE_PER_ENTRY + tmb_offset * PAGE_SIZE );
      }
      // increase found amount
      found_amount += 1;
      // reached necessary amount? => stop loop
      if ( found_amount == page_amount ) {
        stop = true;
      }
    }
  }
  // check found address
  if ( 0 == start_address ) {
    return start_address;
  }
  // debug output
  #if defined( PRINT_MM_VIRT )
    DEBUG_OUTPUT( "Found virtual address %#"PRIxPTR"\r\n", start_address )
  #endif
  for ( size_t i = 0; i < page_amount; ++i ) {
    const uintptr_t addr = start_address + i * PAGE_SIZE;
    // map it
    uint32_t table_idx = SD_VIRTUAL_TABLE_INDEX( addr ) - table_idx_offset;
    uint32_t page_idx = SD_VIRTUAL_PAGE_INDEX( addr );
    // debug output
    #if defined( PRINT_MM_VIRT )
      DEBUG_OUTPUT( "table_idx = %"PRIu32", page_idx = %"PRIu32"\r\n",
        table_idx, page_idx )
    #endif
    // get table
    auto tbl = ( sd_page_table_t* )( TEMPORARY_SPACE_START + table_idx * SD_TBL_SIZE );
    // debug output
    #if defined( PRINT_MM_VIRT )
      DEBUG_OUTPUT( "tbl = %p\r\n", tbl )
    #endif
    // map it non cacheable
    tbl->page[ page_idx ].raw = paddr[ i ] & 0xFFFFF000;
    // set attributes
    tbl->page[ page_idx ].data.type = SD_TBL_SMALL_PAGE;
    tbl->page[ page_idx ].data.bufferable = 1;
    tbl->page[ page_idx ].data.cacheable = 1;
    tbl->page[ page_idx ].data.tex = 1;
    tbl->page[ page_idx ].data.access_permission_0 = SD_MAC_APX0_PRIVILEGED_RW;
    tbl->page[ page_idx ].data.execute_never = 1;
    // clean cache
    cache_clean_mva( ( uintptr_t )&tbl->page[ page_idx ], sizeof( tbl->page[ page_idx ] ) );
    // mark as used
    const uintptr_t tmb_frame = ( addr - TEMPORARY_SPACE_START ) / PAGE_SIZE;
    const uint32_t tmb_index = PAGE_INDEX( tmb_frame );
    const uint32_t tmb_offset = PAGE_OFFSET( tmb_frame );
    temporary_map_bitmap[ tmb_index ] |= 1U << tmb_offset;
  }
  // flush address
  virt_flush_address( virt_current_kernel_context, start_address, page_amount * PAGE_SIZE );
  // ensure correct mapping
  for ( size_t i = 0; i < page_amount; ++i ) {
    const uintptr_t addr = start_address + i * PAGE_SIZE;
    // check translation walk
    uint32_t par = 0;
    __asm__ __volatile__(
      "mcr p15, 0, %1, c7, c8, 0\n\t" // ATS1CPR: Privileged Read Translation
      "isb\n\t"
      "mrc p15, 0, %0, c7, c4, 0\n\t" // Read PAR
      : "=r"( par ) : "r"( addr ) : "memory"
    );
    assert( ( par & 1 ) == 0 ); // assert no fault
    uint64_t test_phys = par & 0xFFFFF000;
    assert( test_phys == paddr[ i ] ); // assert correct mapping
  }
  // return address
  return start_address;
}

/**
 * @fn bool v7_short_unmap(virt_context_t*, uintptr_t, bool)
 * @brief Internal v7 short descriptor unmapping function
 *
 * @param ctx pointer to page context
 * @param vaddr pointer to virtual address
 * @param free_phys flag to free also physical memory
 * @return
 */
bool v7_short_unmap( virt_context_t* ctx, uintptr_t vaddr, const bool free_phys ) {
  // get page index
  const uint32_t page_idx = SD_VIRTUAL_PAGE_INDEX( vaddr );

  // get table for unmapping
  auto table = ( sd_page_table_t* )( uintptr_t )v7_short_create_table( ctx, vaddr, 0 );
  // handle error
  if ( ! table ) {
    return false;
  }

   // map temporary
  table = ( sd_page_table_t* )virt_map_temporary( ( uintptr_t )table, SD_TBL_SIZE );
  // return error
  if ( ! table ) {
    return false;
  }

  // ensure not already mapped
  if ( 0 == table->page[ page_idx ].raw ) {
    // unmap temporary
    virt_unmap_temporary( ( uintptr_t )table, SD_TBL_SIZE );
    // skip rest
    return true;
  }

  // get page
  uintptr_t page = table->page[ page_idx ].raw & 0xFFFFF000;

  // debug output
  #if defined( PRINT_MM_VIRT )
    DEBUG_OUTPUT( "page physical address = %#"PRIxPTR"\r\n", page )
  #endif

  // set page table entry as invalid
  table->page[ page_idx ].raw = SD_TBL_INVALID;

  // free physical page
  if ( true == free_phys ) {
    phys_free_page( page );
  }
  // unmap temporary
  virt_unmap_temporary( ( uintptr_t )table, SD_TBL_SIZE );
  // flush context if running
  virt_flush_address( ctx, vaddr, PAGE_SIZE );

  const uintptr_t min = virt_get_context_min_address( ctx );
  const uintptr_t frame = ( vaddr - min ) / PAGE_SIZE;
  const uint32_t index = PAGE_INDEX( frame );
  const uint32_t offset = PAGE_OFFSET( frame );
  ctx->bitmap[ index ] &= ~( 1U << offset );

  return true;
}

/**
 * @fn void v7_short_unmap_temporary(uintptr_t, size_t)
 * @brief Unmap temporary mapped page again
 *
 * @param addr virtual temporary address
 * @param size size to unmap
 */
void v7_short_unmap_temporary( uintptr_t addr, size_t size ) {
  unmap_temporary( addr, size );
}

/**
 * @fn bool v7_short_set_context(virt_context_t*)
 * @brief Internal v7 short descriptor set context function
 *
 * @param ctx context structure
 * @return
 */
bool v7_short_set_context( virt_context_t* ctx ) {
  // handle invalid
  if (
    VIRT_CONTEXT_TYPE_USER != ctx->type
    && VIRT_CONTEXT_TYPE_KERNEL != ctx->type
  ) {
    return false;
  }
  // user context handling
  if ( VIRT_CONTEXT_TYPE_USER == ctx->type ) {
    // debug output
    #if defined( PRINT_MM_VIRT )
      DEBUG_OUTPUT(
        "list: %p\r\n",
        ( ( sd_context_half_t* )( ( uintptr_t )ctx->context ) )->raw
      )
    #endif
    // Copy page table address to cp15 ( ttbr0 )
    __asm__ __volatile__(
      "mcr p15, 0, %0, c2, c0, 0"
      : : "r" ( ( ( sd_context_half_t* )( ( uintptr_t )ctx->context ) )->raw )
      : "memory"
    );
    // overwrite global pointer
    virt_current_user_context = ctx;
  // kernel context handling
  } else if ( VIRT_CONTEXT_TYPE_KERNEL == ctx->type ) {
    // debug output
    #if defined( PRINT_MM_VIRT )
      DEBUG_OUTPUT(
        "list: %p\r\n",
        ( ( sd_context_total_t* )( ( uintptr_t )ctx->context ) )->raw
      )
    #endif
    // Copy page table address to cp15 ( ttbr1 )
    __asm__ __volatile__(
      "mcr p15, 0, %0, c2, c0, 1"
      : : "r" ( ( ( sd_context_total_t* )( ( uintptr_t )ctx->context ) )->raw )
      : "memory"
    );
    // overwrite global pointer
    virt_current_kernel_context = ctx;
    // debug output
    #if defined( PRINT_MM_VIRT )
      DEBUG_OUTPUT( "done: %p\r\n", ( ( sd_context_total_t* )( ( uintptr_t )ctx->context ) )->raw )
    #endif
  }

  // ensure ttbr write is finished
  barrier_data_sync();
  barrier_instruction_sync();

  return true;
}

/**
 * @fn void v7_short_flush_complete(void)
 * @brief Flush context
 */
void v7_short_flush_complete( void ) {
  ttbcr_t ttbcr;

  // read ttbcr register
  __asm__ __volatile__(
    "mrc p15, 0, %0, c2, c0, 2"
    : "=r" ( ttbcr.raw )
    : : "cc"
  );
  // set split to use ttbr1 and ttbr2 as it will be used later on
  ttbcr.sd.ttbr_split = SD_TTBCR_N_TTBR0_2G;
  ttbcr.sd.large_physical_address_extension = 0;
  // push back value with ttbcr
  __asm__ __volatile__(
    "mcr p15, 0, %0, c2, c0, 2"
    : : "r" ( ttbcr.raw )
    : "cc"
  );

  // invalidate entire unified tlb
  __asm__ __volatile__( "mcr p15, 0, %0, c8, c7, 0" : : "r" ( 0 ) );
  // invalidate entire data tlb
  __asm__ __volatile__( "mcr p15, 0, %0, c8, c6, 0" : : "r" ( 0 ) );
  // invalidate entire instruction tlb
  __asm__ __volatile__( "mcr p15, 0, %0, c8, c5, 0" : : "r" ( 0 ) );
  // invalidate instruction cache
  cache_invalidate_instruction_cache();
  // data synchronization barrier
  barrier_data_sync();
  barrier_instruction_sync();
}

/**
 * @fn void v7_short_flush_address(uintptr_t, size_t)
 * @brief Flush address in short mode
 * @param addr virtual address to flush
 * @param size memory amount
 */
void v7_short_flush_address( uintptr_t addr, const size_t size ) {
  // flush specific address
  const uintptr_t end_address = addr + size;
  while ( addr < end_address ) {
    __asm__ __volatile__( "mcr p15, 0, %0, c8, c3, 3" :: "r"( addr ) : "memory" );
    addr += PAGE_SIZE;
  }
  // invalidate branch prediction
  cache_flush_branch_target();
  // data and instruction barrier
  barrier_data_sync();
  barrier_instruction_sync();
}

/**
 * @fn bool v7_short_prepare_temporary(virt_context_t*)
 * @brief Helper to reserve temporary area for mappings
 *
 * @param ctx context structure
 * @return
 */
bool v7_short_prepare_temporary( virt_context_t* ctx ) {
  // ensure kernel for temporary
  if( VIRT_CONTEXT_TYPE_KERNEL != ctx->type ) {
    return false;
  }
  // allocate bitmap
  temporary_map_bitmap_size = ( TEMPORARY_SPACE_START + TEMPORARY_SPACE_SIZE + 1 ) / PAGE_SIZE / VIRT_PAGE_PER_ENTRY;
  temporary_map_bitmap = aligned_alloc( sizeof( *temporary_map_bitmap ), sizeof( uint32_t ) * temporary_map_bitmap_size );
  if ( ! temporary_map_bitmap ) {
    return false;
  }
  // clear out space
  memset( temporary_map_bitmap, 0, sizeof( uint32_t ) * temporary_map_bitmap_size );

  // allocate tables
  constexpr size_t temporary_size = ( TEMPORARY_SPACE_SIZE + 1 ) / SD_TBL_SIZE;
  // free page table
  const uint64_t phys = phys_find_free_page_range( PAGE_SIZE, temporary_size, PHYS_MEMORY_TYPE_NORMAL );
  // handle error
  if ( INVALID_ADDRESS == phys ) {
    return false;
  }
  uintptr_t table = ( uintptr_t )phys;
  // overwrite page with zero
  memset( ( void* )table, 0, temporary_size );

  // determine offset
  uint32_t start = SD_VIRTUAL_TABLE_INDEX( TEMPORARY_SPACE_START );
  // debug output
  #if defined( PRINT_MM_VIRT )
    uint32_t prev_tbl = 0;
  #endif

  // create tables for temporary area
  for (
    uintptr_t v = TEMPORARY_SPACE_START;
    v < ( TEMPORARY_SPACE_START + TEMPORARY_SPACE_SIZE );
    v += PAGE_SIZE
  ) {
    // table offset
    uint32_t offset = SD_VIRTUAL_TABLE_INDEX( v );
    // determine table size
    uintptr_t tbl = table + ( offset - start ) * SD_TBL_SIZE;
    // debug output
    #if defined( PRINT_MM_VIRT )
      if ( tbl != prev_tbl ) {
        DEBUG_OUTPUT(
          "tbl = %#"PRIxPTR", offset = %"PRIu32", start = %"PRIu32"\r\n",
          tbl,
          offset,
          start
        )
        DEBUG_OUTPUT(
          "table = %#"PRIxPTR", calculated offset = %"PRIx32"\r\n",
          table,
          ( offset - start ) * SD_TBL_SIZE
        )
        prev_tbl = tbl;
      }
    #endif
    // create table
    if ( 0 == v7_short_create_table( ctx, v, tbl ) ) {
      return false;
    }
  }

  uintptr_t map_start = TEMPORARY_SPACE_START;
  constexpr uintptr_t map_end = TEMPORARY_SPACE_START + temporary_size;
  while ( map_start < map_end ) {
    if ( ! v7_short_map(
      ctx,
      map_start,
      table,
      VIRT_MEMORY_TYPE_NORMAL_NC,
      VIRT_PAGE_TYPE_READ | VIRT_PAGE_TYPE_WRITE
    ) ) {
      return false;
    }
    // mark as used
    const uintptr_t frame = ( map_start - TEMPORARY_SPACE_START ) / PAGE_SIZE;
    const uint32_t index = PAGE_INDEX( frame );
    const uint32_t offset = PAGE_OFFSET( frame );
    temporary_map_bitmap[ index ] |= 1U << offset;
    map_start += PAGE_SIZE;
    table += PAGE_SIZE;
  }

  return true;
}

/**
 * @fn virt_context_t* v7_short_create_context(virt_context_type_t)
 * @brief Create context for v7 short descriptor
 *
 * @param type context type to create
 * @return
 */
virt_context_t* v7_short_create_context( virt_context_type_t type ) {
  // determine size
  const size_t size = type == VIRT_CONTEXT_TYPE_KERNEL ? SD_TTBR_SIZE_4G : SD_TTBR_SIZE_2G;
  // determine alignment
  const size_t alignment = type == VIRT_CONTEXT_TYPE_KERNEL ? SD_TTBR_ALIGNMENT_4G : SD_TTBR_ALIGNMENT_2G;
  // reserve space for context
  uint64_t phys;
  if ( !virt_init_get() ) {
    void* tmp = aligned_alloc( alignment, size );
    // handle error
    if ( ! tmp ) {
      return nullptr;
    }
    memset( tmp, 0, size );
    phys = ( uintptr_t )tmp;
    phys = VIRT_2_PHYS( phys );
  } else {
    phys = phys_find_free_page_range( alignment, size, PHYS_MEMORY_TYPE_NORMAL );
    // handle error
    if ( INVALID_ADDRESS == phys ) {
      return nullptr;
    }
  }
  uintptr_t ctx = ( uintptr_t )phys;

  // debug output
  #if defined( PRINT_MM_VIRT )
    DEBUG_OUTPUT( "type: %d, ctx: %#"PRIxPTR"\r\n", type, ctx )
  #endif

  // map temporary
  uintptr_t tmp = virt_map_temporary( ctx, size );
  // handle error
  if ( 0 == tmp ) {
  // free stuff
    if ( ! virt_init_get() ) {
      free( ( void* )PHYS_2_VIRT( ctx ) );
    } else {
      phys_free_page_range( ctx, size );
    }
    return nullptr;
  }
  // initialize with zero
  memset( ( void* )tmp, 0, size );
  // unmap temporary
  virt_unmap_temporary( tmp, size );

  // create new context structure for return
  virt_context_t* context = malloc( sizeof( *context ) );
  // handle error
  if ( ! context ) {
    // unmap temporary
    virt_unmap_temporary( ( uintptr_t )ctx, size );
    // free stuff
    if ( ! virt_init_get() ) {
      free( ( void* )PHYS_2_VIRT( ctx ) );
    } else {
      phys_free_page_range( ctx, size );
    }
    return nullptr;
  }

  // debug output
  #if defined( PRINT_MM_VIRT )
    DEBUG_OUTPUT( "context: %p\r\n", context )
  #endif

  // initialize with zero
  memset( context, 0, sizeof( virt_context_t ) );
  // populate type and context
  context->context = ctx;
  context->type = type;
  // return blank context
  return context;
}

/**
 * @fn bool v7_short_fork_table(sd_page_table_t*, sd_page_table_t*, task_process_t*)
 * @brief Helper to fork page table
 *
 * @param to_fork table to fork
 * @param forked forked table
 * @param proc forked process structure
 * @return
 *
 * @todo check if to fork is shared memory
 */
bool v7_short_fork_table(
  sd_page_table_t* to_fork,
  sd_page_table_t* forked,
  task_process_t* proc
) {
  // copy pages with content
  for ( size_t page_idx = 0; page_idx < 256; page_idx++ ) {
    // just copy value if not mapped
    if( 0 == to_fork->page[ page_idx ].raw ) {
      // just copy raw
      forked->page[ page_idx ].raw = to_fork->page[ page_idx ].raw;
      // skip rest
      continue;
    }

    // get mapped address
    uintptr_t phys_to_fork = to_fork->page[ page_idx ].raw & 0xFFFFF000;
    // handle phys memory is shared
    if ( shared_memory_phys_is_shared( proc, phys_to_fork ) ) {
      // copy completely
      forked->page[ page_idx ].raw = to_fork->page[ page_idx ].raw;
      // skip forking logic
      continue;
    }
    // find free page
    uint64_t phys = phys_find_free_page( PAGE_SIZE, PHYS_MEMORY_TYPE_NORMAL );
    // handle invalid
    if ( INVALID_ADDRESS == phys ) {
      return false;
    }
    // transform uint64_t into uintptr_t for short format
    uintptr_t phys_forked = ( uintptr_t )phys;

    // map both pages temporarily
    uintptr_t page_to_fork = virt_map_temporary( phys_to_fork, PAGE_SIZE );
    if ( ! page_to_fork ) {
      return false;
    }
    uintptr_t page_forked = virt_map_temporary( phys_forked, PAGE_SIZE );
    if ( ! page_forked ) {
      virt_unmap_temporary( ( uintptr_t )page_to_fork, PAGE_SIZE );
      return false;
    }

    // copy content
    memcpy( ( void* )page_forked, ( const void* )page_to_fork, PAGE_SIZE );

    // copy attributes completely
    memcpy(
      &forked->page[ page_idx ],
      &to_fork->page[ page_idx ],
      sizeof( sd_page_small_t )
    );
    // erase old address and set new one
    forked->page[ page_idx ].data.frame = 0;
    forked->page[ page_idx ].raw |= phys_forked & 0xFFFFF000;

    // unmap again
    virt_unmap_temporary( ( uintptr_t )page_to_fork, PAGE_SIZE );
    virt_unmap_temporary( ( uintptr_t )page_forked, PAGE_SIZE );
  }
  // return success
  return true;
}

/**
 * @fn bool v7_short_fork_global_directory(sd_context_half_t*, sd_context_half_t*, task_process_t*)
 * @brief Helper to fork global directory / context
 *
 * @param to_fork context to fork
 * @param forked forked context
 * @param proc forked process structure
 * @return
 */
bool v7_short_fork_global_directory(
  sd_context_half_t* to_fork,
  sd_context_half_t* forked,
  task_process_t* proc
) {
  for ( size_t gpd_idx = 0; gpd_idx < 2048; gpd_idx++ ) {
    // get middle table
    const sd_context_table_t* pmd_tbl_to_fork = &to_fork->table[ gpd_idx ];
    sd_context_table_t* pmd_tbl_forked = &forked->table[ gpd_idx ];
    // get middle directory to fork
    uintptr_t pmd_phys_to_fork = pmd_tbl_to_fork->raw & 0xFFFFFC00;
    // skip if not mapped!
    if ( 0 == pmd_phys_to_fork ) {
      continue;
    }
    // debug output
    #if defined( PRINT_MM_VIRT )
      DEBUG_OUTPUT( "pmd_phys_to_fork = %#"PRIxPTR"\r\n", pmd_phys_to_fork )
    #endif

    // create page table
    uintptr_t pmd_phys_forked = get_new_table( 0 );
    // handle not enough memory
    if ( 0 == pmd_phys_forked ) {
      return false;
    }
    // debug output
    #if defined( PRINT_MM_VIRT )
      DEBUG_OUTPUT( "pmd_phys_forked = %#"PRIxPTR"\r\n", pmd_phys_forked )
    #endif

    // copy all attributes
    memcpy( pmd_tbl_forked, pmd_tbl_to_fork, sizeof( sd_context_table_t ) );
    // erase old address and set new one
    pmd_tbl_forked->data.frame = 0;
    pmd_tbl_forked->raw |= pmd_phys_forked & 0xFFFFFC00;

    // map both temporarily
    auto pmd_to_fork = ( sd_page_table_t* )virt_map_temporary( pmd_phys_to_fork, SD_TBL_SIZE );
    if ( ! pmd_to_fork ) {
      return false;
    }
    // debug output
    #if defined( PRINT_MM_VIRT )
      DEBUG_OUTPUT( "pmd_to_fork = %p\r\n", pmd_to_fork )
    #endif
    auto const pmd_forked = ( sd_page_table_t* )virt_map_temporary( pmd_phys_forked, SD_TBL_SIZE );
    if ( ! pmd_forked ) {
      virt_unmap_temporary( ( uintptr_t )pmd_to_fork, SD_TBL_SIZE );
      return false;
    }
    // debug output
    #if defined( PRINT_MM_VIRT )
      DEBUG_OUTPUT( "pmd_forked = %p\r\n", pmd_to_fork )
    #endif
    // prepare new table
    memset( ( void* )pmd_forked, 0, SD_TBL_SIZE );

    // fork middle directory
    if ( ! v7_short_fork_table( pmd_to_fork, pmd_forked, proc ) ) {
      virt_unmap_temporary( ( uintptr_t )pmd_to_fork, SD_TBL_SIZE );
      virt_unmap_temporary( ( uintptr_t )pmd_forked, SD_TBL_SIZE );
      return false;
    }

    // unmap again
    virt_unmap_temporary( ( uintptr_t )pmd_to_fork, SD_TBL_SIZE );
    virt_unmap_temporary( ( uintptr_t )pmd_forked, SD_TBL_SIZE );
  }
  // return success
  return true;
}

/**
 * @fn virt_context_t* v7_short_fork_context(virt_context_t*, task_process_t*)
 * @brief Fork virtual context without long page address extension
 * @param ctx context to fork
 * @param proc forked process structure
 * @return forked context or nullptr
 */
virt_context_t* v7_short_fork_context( virt_context_t* ctx, task_process_t* proc ) {
  // create new context
  virt_context_t* forked = virt_create_context( ctx->type );
  if ( ! forked ) {
    return nullptr;
  }
  memcpy( forked->bitmap, ctx->bitmap, ctx->bitmap_length );
  forked->bitmap_length = ctx->bitmap_length;

  // map passed context temporarily
  uintptr_t ctx_to_fork = virt_map_temporary(
    ( uintptr_t )ctx->context, SD_TTBR_SIZE_2G );
  // handle error
  if ( 0 == ctx_to_fork ) {
    assert( virt_destroy_context( forked, false ) )
    return nullptr;
  }
  // map new context temporarily
  uintptr_t ctx_forked = virt_map_temporary(
    ( uintptr_t )forked->context, SD_TTBR_SIZE_2G );
  // handle error
  if ( 0 == ctx_forked ) {
    virt_unmap_temporary( ctx_to_fork, SD_TTBR_SIZE_2G );
    assert( virt_destroy_context( forked, false ) )
    return nullptr;
  }
  // clear page
  memset( ( void* )ctx_forked, 0, SD_TTBR_SIZE_2G );

  // kickstart forking
  if ( ! v7_short_fork_global_directory(
    ( sd_context_half_t* )ctx_to_fork,
    ( sd_context_half_t* )ctx_forked,
    proc
  ) ) {
    virt_unmap_temporary( ctx_to_fork, SD_TTBR_SIZE_2G );
    virt_unmap_temporary( ctx_forked, SD_TTBR_SIZE_2G );
    assert( virt_destroy_context( forked, false ) )
    return nullptr;
  }

  // unmap temporary
  virt_unmap_temporary( ( uintptr_t )ctx_to_fork, SD_TTBR_SIZE_2G );
  virt_unmap_temporary( ( uintptr_t )ctx_forked, SD_TTBR_SIZE_2G );

  return forked;
}

/**
 * @fn void v7_short_destroy_table(sd_page_table_t*)
 * @brief Helper to destroy passed page table
 *
 * @param table table to destroy
 */
void v7_short_destroy_table( sd_page_table_t* table ) {
  // copy pages with content
  for ( size_t page_idx = 0; page_idx < 256; page_idx++ ) {
    // just copy value if not mapped
    if( 0 == table->page[ page_idx ].raw ) {
      continue;
    }
    // get mapped address
    uintptr_t phys_to_destroy = table->page[ page_idx ].raw & 0xFFFFF000;
    // free space
    phys_free_page( phys_to_destroy );
    // unset table entry
    table->page[ page_idx ].raw = 0;
  }
}

/**
 * @fn bool v7_short_destroy_global_directory(sd_context_half_t*)
 * @brief Helper to destroy passed context / global directory
 *
 * @param ctx context to destroy
 * @return
 */
bool v7_short_destroy_global_directory( sd_context_half_t* ctx ) {
  for ( size_t gpd_idx = 0; gpd_idx < 2048; gpd_idx++ ) {
    // get middle table
    sd_context_table_t* pmd_tbl_to_destroy = &ctx->table[ gpd_idx ];
    // get middle directory to fork
    uintptr_t pmd_phys_to_destroy = pmd_tbl_to_destroy->raw & 0xFFFFFC00;
    // skip if not mapped!
    if ( 0 == pmd_phys_to_destroy ) {
      continue;
    }

    // map both temporarily
    sd_page_table_t* pmd_to_destroy = ( sd_page_table_t* )
      virt_map_temporary( pmd_phys_to_destroy, SD_TBL_SIZE );
    if ( ! pmd_to_destroy ) {
      return false;
    }

    // fork middle directory
    v7_short_destroy_table( pmd_to_destroy );

    // unmap again
    virt_unmap_temporary( ( uintptr_t )pmd_to_destroy, SD_TBL_SIZE );
    // destroy table
    get_new_table( pmd_phys_to_destroy );
    // set to invalid
    ctx->table[ gpd_idx ].raw = 0;
  }
  // return success
  return true;
}

/**
 * @fn bool v7_short_destroy_context(virt_context_t*, bool)
 * @brief Destroy context for v7 short descriptor
 *
 * @param ctx context to destroy
 * @param unmap_only
 * @return
 */
bool v7_short_destroy_context( virt_context_t* ctx, bool unmap_only ) {
  // check context to be not active
  if (
    (
      ctx == virt_current_kernel_context
      || ctx == virt_current_user_context
    ) && false == unmap_only
  ) {
    return false;
  }
  // invalidate caches
  cache_invalidate_save();
  // map temporarily
  sd_context_half_t* ctx_mapped = ( sd_context_half_t* )virt_map_temporary(
    ( uintptr_t )ctx->context, SD_TTBR_SIZE_2G );
  if ( ! ctx_mapped  ) {
    return false;
  }
  // destroy global directory
  if ( ! v7_short_destroy_global_directory( ctx_mapped ) ) {
    virt_unmap_temporary( ( uintptr_t )ctx_mapped, SD_TTBR_SIZE_2G );
    return false;
  }
  // unmap directory
  virt_unmap_temporary( ( uintptr_t )ctx_mapped, SD_TTBR_SIZE_2G );
  // free up context
  if ( ! unmap_only ) {
    // free physical page range
    phys_free_page_range( ctx->context, SD_TTBR_SIZE_2G );
    // free bitmap
    if ( ctx->bitmap ) {
      free( ctx->bitmap );
    }
    // free structure
    free( ctx );
  } else {
    virt_flush_complete();
  }
  // return success
  return true;
}

/**
 * @fn void v7_short_prepare(void)
 * @brief Method to prepare
 */
void v7_short_prepare( void ) {
  sctlr_t sctlr;
  // load sctlr register content
  __asm__ __volatile__(
    "mrc p15, 0, %0, c1, c0, 0"
    : "=r" ( sctlr.raw )
    : : "cc"
  );
  // debug output
  #if defined( PRINT_MM_VIRT )
    DEBUG_OUTPUT( "sctlr = %#"PRIx32"\r\n", sctlr.raw )
  #endif
  // set access flag to 0 within sctlr
  sctlr.data.access_flag_enable = 0;
  // set TRE flag to 0 within sctlr
  sctlr.data.tex_remap_enable = 0;
  // debug output
  #if defined( PRINT_MM_VIRT )
    DEBUG_OUTPUT( "sctlr = %#"PRIx32"\r\n", sctlr.raw )
  #endif
  // write back changes
  __asm__ __volatile__(
    "mcr p15, 0, %0, c1, c0, 0"
    : : "r" ( sctlr.raw )
    : "cc"
  );

  dacr_t dacr;
  // load dacr register content
  __asm__ __volatile__(
    "mrc p15, 0, %0, c3, c0, 0"
    : "=r" ( dacr.raw )
    : : "cc"
  );
  // debug output
  #if defined( PRINT_MM_VIRT )
    DEBUG_OUTPUT( "dacr = %#"PRIx32"\r\n", dacr.raw )
  #endif
  // set domains
  dacr.data.d0 = SD_DOMAIN_CLIENT;
  dacr.data.d1 = SD_DOMAIN_CLIENT;
  dacr.data.d2 = SD_DOMAIN_CLIENT;
  dacr.data.d3 = SD_DOMAIN_CLIENT;
  dacr.data.d4 = SD_DOMAIN_CLIENT;
  dacr.data.d5 = SD_DOMAIN_CLIENT;
  dacr.data.d6 = SD_DOMAIN_CLIENT;
  dacr.data.d7 = SD_DOMAIN_CLIENT;
  dacr.data.d8 = SD_DOMAIN_CLIENT;
  dacr.data.d9 = SD_DOMAIN_CLIENT;
  dacr.data.d10 = SD_DOMAIN_CLIENT;
  dacr.data.d11 = SD_DOMAIN_CLIENT;
  dacr.data.d12 = SD_DOMAIN_CLIENT;
  dacr.data.d13 = SD_DOMAIN_CLIENT;
  dacr.data.d14 = SD_DOMAIN_CLIENT;
  dacr.data.d15 = SD_DOMAIN_CLIENT;
  // debug output
  #if defined( PRINT_MM_VIRT )
    DEBUG_OUTPUT( "dacr = %#"PRIx32"\r\n", dacr.raw )
  #endif
  // write back changes
  __asm__ __volatile__(
    "mcr p15, 0, %0, c3, c0, 0"
    : : "r" ( dacr.raw )
    : "cc"
  );
}

/**
 * @fn bool v7_short_is_mapped_in_context(virt_context_t*, uintptr_t)
 * @brief Checks whether address is mapped or not
 *
 * @param ctx
 * @param addr
 * @return
 */
bool v7_short_is_mapped_in_context( virt_context_t* ctx, uintptr_t addr ) {
  // get page index
  uint32_t page_idx = SD_VIRTUAL_PAGE_INDEX( addr );
  bool mapped = false;

  // get table for checking
  sd_page_table_t* table = ( sd_page_table_t* )(
    ( uintptr_t )v7_short_create_table( ctx, addr, 0 ) );
  // handle error
  if ( ! table ) {
    return false;
  }

  // debug output
  #if defined( PRINT_MM_VIRT )
    DEBUG_OUTPUT( "table: %p\r\n", table )
  #endif
  // map temporary
  table = ( sd_page_table_t* )virt_map_temporary( ( uintptr_t )table, SD_TBL_SIZE );
  // not mapped if nullptr
  if ( ! table ) {
    return false;
  }

  // debug output
  #if defined( PRINT_MM_VIRT )
    DEBUG_OUTPUT( "table: %p\r\n", table )
    DEBUG_OUTPUT(
      "table->page[ %"PRIu32" ] = %#"PRIx32"\r\n",
      page_idx, table->page[ page_idx ].raw
    )
  #endif
  // switch flag to true if mapped
  if ( 0 != table->page[ page_idx ].raw ) {
    mapped = true;
  }
  // unmap temporary
  virt_unmap_temporary( ( uintptr_t )table, SD_TBL_SIZE );
  // return flag
  return mapped;
}

/**
 * @fn uint64_t v7_short_get_mapped_address_in_context(virt_context_t*, uintptr_t)
 * @brief Get mapped physical address
 *
 * @param ctx
 * @param addr
 * @return
 */
uint64_t v7_short_get_mapped_address_in_context(
  virt_context_t* ctx,
  uintptr_t addr
) {
  // handle temporary area
  if ( addr >= TEMPORARY_SPACE_START && addr < TEMPORARY_SPACE_START + TEMPORARY_SPACE_SIZE ) {
    return get_temporary_mapping( addr );
  }

  // get page index
  uint32_t page_idx = SD_VIRTUAL_PAGE_INDEX( addr );
  uint64_t phys;

  // get table for checking
  sd_page_table_t* table = ( sd_page_table_t* )(
    ( uintptr_t )v7_short_create_table( ctx, addr, 0 ) );
  // handle error
  if ( ! table ) {
    return INVALID_ADDRESS;
  }

  // debug output
  #if defined( PRINT_MM_VIRT )
    DEBUG_OUTPUT( "table: %p\r\n", table )
  #endif
  // map temporary
  table = ( sd_page_table_t* )virt_map_temporary( ( uintptr_t )table, SD_TBL_SIZE );
  // not mapped if nullptr
  if ( ! table ) {
    return INVALID_ADDRESS;
  }
  // handle not mapped
  if ( 0 == table->page[ page_idx ].raw ) {
    return INVALID_ADDRESS;
  }

  // debug output
  #if defined( PRINT_MM_VIRT )
    DEBUG_OUTPUT( "table: %p\r\n", table )
    DEBUG_OUTPUT(
      "table->page[ %"PRIu32" ] = %#"PRIx32"\r\n",
      page_idx,
      table->page[ page_idx ].raw
    )
  #endif
  // get mapped address
  phys = ( uint64_t )( table->page[ page_idx ].raw & 0xFFFFF000 );
  // unmap temporary
  virt_unmap_temporary( ( uintptr_t )table, SD_TBL_SIZE );
  // return physical address
  return phys;
}

/**
 * @fn uintptr_t v7_short_prefetch_fault_address(void)
 * @brief Get prefetch fault address
 *
 * @return
 */
uintptr_t v7_short_prefetch_fault_address( void ) {
  // variable for faulting address
  uintptr_t address;
  // get faulting address
  __asm__ __volatile__(
    "mrc p15, 0, %0, c6, c0, 2" : "=r" ( address ) : : "cc"
  );
  // return faulting address
  return address;
}

/**
 * @fn uintptr_t v7_short_prefetch_status(void)
 * @brief Get prefetch status
 *
 * @return
 */
uintptr_t v7_short_prefetch_status( void ) {
  // variable for faulting address
  uintptr_t fault_status;
  // get faulting address
  __asm__ __volatile__(
    "mrc p15, 0, %0, c5, c0, 1" : "=r" ( fault_status ) : : "cc"
  );
  // extract fault status
  fault_status = fault_status & 0x7;
  // return fault
  return fault_status;
}

/**
 * @fn uintptr_t v7_short_data_fault_address(void)
 * @brief Get data abort fault address
 *
 * @return
 */
uintptr_t v7_short_data_fault_address( void ) {
  // variable for faulting address
  uintptr_t address;
  // get faulting address
  __asm__ __volatile__(
    "mrc p15, 0, %0, c6, c0, 0" : "=r" ( address ) : : "cc"
  );
  // return faulting address
  return address;
}

/**
 * @fn uintptr_t v7_short_data_status(void)
 * @brief Get data abort status
 *
 * @return
 */
uintptr_t v7_short_data_status( void ) {
  // variable for faulting address
  uintptr_t fault_status;
  // get faulting address
  __asm__ __volatile__(
    "mrc p15, 0, %0, c5, c0, 0" : "=r" ( fault_status ) : : "cc"
  );
  // extract fault status
  fault_status = fault_status & 0x7;
  // return fault
  return fault_status;
}
