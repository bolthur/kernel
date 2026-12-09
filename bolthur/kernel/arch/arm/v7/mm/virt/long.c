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
#include "../../../../../entry.h"
#include "../../../../../cache.h"
#include "../../../../../mm/phys.h"
#include "../../../../../mm/shared.h"
#if defined( PRINT_MM_VIRT )
  #include "../../../../../lib/inttypes.h"
  #include "../../../../../debug/debug.h"
#endif
#include "../../../barrier.h"
#include "../../../cache.h"
#include "long.h"
#include "../../register/sctlr.h"
#include "../../register/ttbcr.h"

/**
 * @brief Temporary space start for long descriptor format
 */
#define TEMPORARY_SPACE_START 0xF1000000

/**
 * @brief Temporary space size for long descriptor format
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
 * @brief Initial middle directory for context
 */
static ld_middle_page_directory initial_middle_directory[ 4 ]
  __bootstrap_data __aligned( PAGE_SIZE );

/**
 * @brief Initial context
 */
static ld_global_page_directory_t initial_context
  __bootstrap_data __aligned( PAGE_SIZE );

/**
 * @fn void v7_long_startup_setup(void)
 * @brief Helper to setup initial paging with large page address extension
 */
__bootstrap void v7_long_startup_setup( void ) {
  // variables
  ttbcr_t ttbcr;
  uint32_t x;
  uint32_t y;

  // Prepare initial context
  for ( x = 0; x < 512; x++ ) {
    initial_context.raw[ x ] = 0;
  }
  // Prepare middle directories
  for ( x = 0; x < 4; x++ ) {
    for ( y = 0; y < 512; y++ ) {
      initial_middle_directory[ x ].raw[ y ] = 0;
    }
  }

  // Set middle directory tables
  for ( x = 0; x < 4; x++ ) {
    initial_context.table[ x ].data.type = LD_TYPE_TABLE;
    initial_context.table[ x ].raw |= ( uint64_t )(
      ( uintptr_t )initial_middle_directory[ x ].raw
    );
  }

  // determine max
  uintptr_t max = ROUND_UP_TO_FULL_PAGE( VIRT_2_PHYS( &__kernel_end ) );
  // shift max
  max >>= 21;
  // minimum is 1
  if ( 0 == max ) {
    max = 1;
  }

  // Map initial memory
  for ( x = 0; x < max; x++ ) {
    v7_long_startup_map( x << 21, x << 21 );
    if ( KERNEL_OFFSET ) {
      v7_long_startup_map( x << 21, ( x + ( KERNEL_OFFSET >> 21 ) ) << 21 );
    }
  }

  // Set initial context
  __asm__ __volatile__(
    "mcrr p15, 0, %0, %1, c2"
    : : "r" ( initial_context.raw ), "r" ( 0 )
    : "memory"
  );

  // prepare ttbcr
  ttbcr.raw = 0;
  // set large physical address extension bit
  ttbcr.lpae.large_physical_address_extension = 1;
  // push value to ttbcr
  __asm__ __volatile__(
    "mcr p15, 0, %0, c2, c0, 2"
    : : "r" ( ttbcr.raw )
    : "cc"
  );
}

/**
 * @fn void v7_long_startup_map(uint64_t, uintptr_t)
 * @brief Method to perform identity map
 *
 * @param phys physical address
 * @param virt virtual address
 */
__bootstrap void v7_long_startup_map( const uint64_t phys, const uintptr_t virt ) {
  // determine index for getting middle directory
  const uint32_t pmd_index = LD_VIRTUAL_PMD_INDEX( virt );
  // determine index for getting table directory
  const uint32_t tbl_index = LD_VIRTUAL_TABLE_INDEX( virt );

  // skip if already set
  if ( 0 != initial_middle_directory[ pmd_index ].raw[ tbl_index ] ) {
    return;
  }
  // set section
  initial_middle_directory[ pmd_index ].section[ tbl_index ].raw = LD_PHYSICAL_SECTION_L2_ADDRESS( phys );
  initial_middle_directory[ pmd_index ].section[ tbl_index ].data.type = LD_TYPE_SECTION;
  initial_middle_directory[ pmd_index ].section[ tbl_index ].data.lower_attr_access = 1;
}

/**
 * @fn void v7_long_startup_enable(void)
 * @brief Method to enable initial virtual memory
 */
__bootstrap void v7_long_startup_enable( void ) {
  sctlr_t reg;
  // Get content from control register
  __asm__ __volatile__( "mrc p15, 0, %0, c1, c0, 0" : "=r" ( reg.raw ) : : "cc" );
  // enable mmu by setting bit 0
  reg.data.mmu = 1;
  // push back value with mmu enabled bit set
  __asm__ __volatile__( "mcr p15, 0, %0, c1, c0, 0" : : "r" ( reg.raw ) : "cc" );
}

/**
 * @fn void v7_long_startup_flush(void)
 * @brief Flush startup context
 */
__bootstrap void v7_long_startup_flush( void ) {
  ttbcr_t ttbcr;

  // read ttbcr register
  __asm__ __volatile__(
    "mrc p15, 0, %0, c2, c0, 2"
    : "=r" ( ttbcr.raw )
    : : "cc"
  );
  ttbcr.raw = 0;
  ttbcr.lpae.large_physical_address_extension = 1;
  // push back value with ttbcr
  __asm__ __volatile__(
    "mcr p15, 0, %0, c2, c0, 2"
    : : "r" ( ttbcr.raw )
    : "cc"
  );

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
 * @fn uintptr_t map_temporary(uint64_t, size_t)
 * @brief Map physical space to temporary
 *
 * @param start physical start address
 * @param size size to map
 * @return mapped address
 */
static uintptr_t map_temporary( uint64_t start, size_t size ) {
  // determine offset
  const uint32_t offset = start % PAGE_SIZE;
  start -= offset;
  size += offset;
  // find free space to map
  uint32_t page_amount = ( uint32_t )( ( size + PAGE_SIZE - 1 ) / PAGE_SIZE );
  // minimum: 1 page
  if ( 1 > page_amount ) {
    page_amount++;
  }
  uint32_t found_amount = 0;
  uintptr_t start_address = 0;
  bool stop = false;
  // stop here if not initialized
  if ( true != virt_init_get() ) {
    // map initially
    for ( size_t i = ( size_t )start; i < start + size; i += PAGE_SIZE ) {
      virt_startup_map( i, i );
    }
    // return start address
    return ( uintptr_t )start;
  }
  // debug output
  #if defined( PRINT_MM_VIRT )
    DEBUG_OUTPUT( "start = %#"PRIx64"\r\n", start )
  #endif
  // determine offset and subtract start
  constexpr uint32_t table_idx_offset = LD_VIRTUAL_TABLE_INDEX( TEMPORARY_SPACE_START );
  // debug output
  #if defined( PRINT_MM_VIRT )
    DEBUG_OUTPUT(
      "start = %#"PRIx64", page_amount = %"PRIu32", offset = %#"PRIx32"\r\n",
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
  // stop if nothing has been found
  if ( 0 == start_address ) {
    return start_address;
  }
  // debug output
  #if defined( PRINT_MM_VIRT )
    DEBUG_OUTPUT( "Found virtual address %#"PRIxPTR"\r\n", start_address )
  #endif
  // cache original start for later check
  uint64_t original_start = start;
  // map amount of pages
  for ( uint32_t i = 0; i < page_amount; ++i ) {
    uintptr_t addr = start_address + i * PAGE_SIZE;
    // map it
    uint32_t page_idx = LD_VIRTUAL_PAGE_INDEX( addr );
    uint32_t table_idx = LD_VIRTUAL_TABLE_INDEX( addr ) - table_idx_offset;
    // debug output
    #if defined( PRINT_MM_VIRT )
      DEBUG_OUTPUT(
        "addr = %#"PRIxPTR", table_idx_offset = %"PRIu32", table_idx = %"PRIu32", "
        "page_idx = %"PRIu32"\r\n",
        addr,
        table_idx_offset,
        table_idx,
        page_idx
      )
    #endif
    // get table
    auto tbl = ( ld_page_table_t* )( TEMPORARY_SPACE_START + table_idx * PAGE_SIZE );
    // debug output
    #if defined( PRINT_MM_VIRT )
      DEBUG_OUTPUT( "tbl = %p\r\n", tbl )
      DEBUG_OUTPUT(
        "tbl->page[ page_idx ].raw = %#"PRIx64"\r\n",
        tbl->page[ page_idx ].raw
      )
    #endif
    // handle it non cacheable
    // set page
    tbl->page[ page_idx ].raw = LD_PHYSICAL_PAGE_ADDRESS( start );
    // set only necessary attributes
    tbl->page[ page_idx ].data.type = LD_TYPE_PAGE;
    tbl->page[ page_idx ].data.lower_attr_access = 1;
    tbl->page[ page_idx ].data.lower_attr_shared = 0x3;
    tbl->page[ page_idx ].data.lower_attr_memory_attribute = 3;
    // clean cache
    cache_clean_mva( ( uintptr_t )&tbl->page[ page_idx ], sizeof( tbl->page[ page_idx ] ) );
    // debug output
    #if defined( PRINT_MM_VIRT )
      DEBUG_OUTPUT( "tbl = %p\r\n", tbl )
      DEBUG_OUTPUT(
        "tbl->page[ page_idx ].raw = %#"PRIx64"\r\n",
        tbl->page[ page_idx ].raw
      )
    #endif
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
    DEBUG_OUTPUT(
      "ret = %#"PRIxPTR"\r\n",
      ( uintptr_t )( start_address + offset )
    )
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
  // stop here if not initialized
  if ( true != virt_init_get() ) {
    return;
  }
  // determine offset and subtract start
  const size_t offset = addr % PAGE_SIZE;
  addr = addr - offset;
  size += offset;
  uint32_t page_amount = ( uint32_t )( ( size + PAGE_SIZE - 1 ) / PAGE_SIZE );
  // handle no page
  if ( 1 > page_amount ) {
    ++page_amount;
  }
  // determine table index offset
  uint32_t table_idx_offset = LD_VIRTUAL_TABLE_INDEX( TEMPORARY_SPACE_START );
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
  // clear cache
  cache_clean_invalidate_mva( addr, page_amount * PAGE_SIZE );
  // loop and unmap
  while ( addr < end ) {
    const uint32_t table_idx = LD_VIRTUAL_TABLE_INDEX( addr ) - table_idx_offset;
    const uint32_t page_idx = LD_VIRTUAL_PAGE_INDEX( addr );
    // get table
    auto tbl = ( ld_page_table_t* )( TEMPORARY_SPACE_START + table_idx * PAGE_SIZE );
    // debug output
    #if defined( PRINT_MM_VIRT )
      DEBUG_OUTPUT( "tbl = %p\r\n", tbl )
    #endif
    // unmap
    tbl->page[ page_idx ].raw = 0;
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
 * @param addr address to get mapping of
 * @return
 */
static uint64_t get_temporary_mapping( uintptr_t addr ) {
  // determine offset and subtract start
  const size_t offset = addr % PAGE_SIZE;
  addr -= offset;
  // stop here if not initialized
  if ( true != virt_init_get() ) {
    return INVALID_ADDRESS;
  }
  // determine table index offset
  uint32_t table_idx_offset = LD_VIRTUAL_TABLE_INDEX( TEMPORARY_SPACE_START );
  // debug output
  #if defined( PRINT_MM_VIRT )
    DEBUG_OUTPUT( "table_idx_offset = %"PRIu32"\r\n", table_idx_offset )
  #endif
  const uint32_t table_idx = LD_VIRTUAL_TABLE_INDEX( addr ) - table_idx_offset;
  const uint32_t page_idx = LD_VIRTUAL_PAGE_INDEX( addr );
  // get table
  auto const tbl = ( ld_page_table_t* )( TEMPORARY_SPACE_START + table_idx * PAGE_SIZE );
  // debug output
  #if defined( PRINT_MM_VIRT )
    DEBUG_OUTPUT( "tbl = %p\r\n", tbl )
  #endif
  // return physical address
  return LD_PHYSICAL_PAGE_ADDRESS( tbl->page[ page_idx ].raw );
}

/**
 * @fn uint64_t get_new_table(uint64_t)
 * @brief Get the new table object
 *
 * @param table set to non zero for destroying a table
 * @return address to new table or 0 if it was used for free up
 */
static uint64_t get_new_table( const uint64_t table ) {
  // handle free only if set
  if ( 0 != table ) {
    phys_free_page( table );
    return 0;
  }
  // get new page
  const uint64_t addr = phys_find_free_page( PAGE_SIZE, PHYS_MEMORY_TYPE_NORMAL );
  // debug output
  #if defined( PRINT_MM_VIRT )
    DEBUG_OUTPUT( "addr = %#"PRIx64"\r\n", addr )
  #endif
  // handle error
  if ( INVALID_ADDRESS == addr ) {
    return 0;
  }
  // debug output
  #if defined( PRINT_MM_VIRT )
    DEBUG_OUTPUT( "addr = %#"PRIx64"\r\n", addr )
  #endif

  // map temporarily
  uintptr_t tmp = virt_map_temporary( addr, PAGE_SIZE );
  // handle error
  if ( ! tmp ) {
    phys_free_page( addr );
    return tmp;
  }
  // overwrite page with zero
  memset( ( void* )tmp, 0, PAGE_SIZE );
  // unmap page again
  virt_unmap_temporary( tmp, PAGE_SIZE );

  // return address
  return addr;
}

/**
 * @fn uint64_t v7_long_create_table(virt_context_t*, uintptr_t, uint64_t)
 * @brief Internal v7 long descriptor create table function
 *
 * @param ctx context to create table for
 * @param addr address the table is necessary for
 * @param table page table address
 * @return address of created and prepared table
 */
uint64_t v7_long_create_table(
  virt_context_t* ctx,
  uintptr_t addr,
  [[maybe_unused]] uint64_t table
) {
  // get table idx
  uint32_t pmd_idx = LD_VIRTUAL_PMD_INDEX( addr );
  uint32_t tbl_idx = LD_VIRTUAL_TABLE_INDEX( addr );
  uint64_t phys_l1table;
  bool l1table = false;

  // debug output
  #if defined( PRINT_MM_VIRT )
    DEBUG_OUTPUT(
      "create long descriptor table for address %#"PRIxPTR" for context %#"PRIxPTR"\r\n",
      addr, ( uintptr_t )ctx
    )
    DEBUG_OUTPUT( "pmd_idx = %"PRIu32", tbl_idx = %"PRIu32"\r\n", pmd_idx, tbl_idx )
  #endif

  // get context
  ld_global_page_directory_t* context = ( ld_global_page_directory_t* )
    virt_map_temporary( ctx->context, PAGE_SIZE );
  // handle error
  if ( ! context ) {
    // debug output
    #if defined( PRINT_MM_VIRT )
      DEBUG_OUTPUT( "Error while mapping context temporarily\r\n" )
    #endif
    return 0;
  }

  // debug output
  #if defined( PRINT_MM_VIRT )
    DEBUG_OUTPUT( "context = %p\r\n", context )
  #endif

  // get pmd table from pmd
  ld_context_table_level1_t* pmd_tbl = &context->table[ pmd_idx ];
  // debug output
  #if defined( PRINT_MM_VIRT )
    DEBUG_OUTPUT( "pmd_tbl->raw = %#"PRIx64"\r\n", pmd_tbl->raw )
  #endif

  // create it if not yet created
  if ( 0 == pmd_tbl->raw ) {
    // set indicator for error cleanup
    l1table = true;
    // debug output
    #if defined( PRINT_MM_VIRT )
      DEBUG_OUTPUT( "requesting new l1 table\r\n" )
    #endif
    // populate level 1 table
    phys_l1table = get_new_table( 0 );
    if ( 0 == phys_l1table ) {
      // debug output
      #if defined( PRINT_MM_VIRT )
        DEBUG_OUTPUT( "Error while receiving new table\r\n" )
      #endif
      // unmap temporary
      virt_unmap_temporary( ( uintptr_t )context, PAGE_SIZE );
      // return 0 as error
      return phys_l1table;
    }
    pmd_tbl->raw = LD_PHYSICAL_TABLE_ADDRESS( phys_l1table );
    // set attribute
    pmd_tbl->data.attr_ns_table = ctx->type == VIRT_CONTEXT_TYPE_USER ? 1 : 0;
    pmd_tbl->data.type = LD_TYPE_TABLE;
    // debug output
    #if defined( PRINT_MM_VIRT )
      DEBUG_OUTPUT( "pmd_tbl->raw = %#"PRIx64"\r\n", pmd_tbl->raw )
    #endif
  }

  // page middle directory
  ld_middle_page_directory* pmd = ( ld_middle_page_directory* )
    virt_map_temporary( LD_PHYSICAL_TABLE_ADDRESS( pmd_tbl->raw ), PAGE_SIZE );
  // handle error
  if ( ! pmd ) {
    // debug output
    #if defined( PRINT_MM_VIRT )
      DEBUG_OUTPUT( "error while mapping pmd temporarily\r\n" )
    #endif
    if ( l1table ) {
      // free table
      get_new_table( phys_l1table );
      // unset pmd
      pmd_tbl->raw = 0;
      // unmap temporary
      virt_unmap_temporary( ( uintptr_t )context, PAGE_SIZE );
    }
    // revert made changes
    return 0;
  }

  // debug output
  #if defined( PRINT_MM_VIRT )
    DEBUG_OUTPUT( "pmd_tbl = %p, pmd = %p\r\n", pmd_tbl, pmd )
  #endif

  // get page table
  ld_context_table_level2_t* tbl_tbl = &pmd->table[ tbl_idx ];

  // debug output
  #if defined( PRINT_MM_VIRT )
    DEBUG_OUTPUT( "tbl_tbl = %p\r\n", tbl_tbl )
  #endif

  // create if not yet created
  if ( 0 == tbl_tbl->raw ) {
    // debug output
    #if defined( PRINT_MM_VIRT )
      DEBUG_OUTPUT( "requesting new l2 table\r\n" )
    #endif
    // populate level 2 table
    const uint64_t phys_l2table = get_new_table( 0 );
    // handle error
    if ( 0 == phys_l2table ) {
      // debug output
      #if defined( PRINT_MM_VIRT )
        DEBUG_OUTPUT( "error while requesting new l2 table\r\n" )
      #endif
      if ( l1table ) {
        // free table
        get_new_table( phys_l1table );
        // unset pmd
        pmd_tbl->raw = 0;
        // unmap temporary
        virt_unmap_temporary( ( uintptr_t )context, PAGE_SIZE );
        virt_unmap_temporary( ( uintptr_t )pmd, PAGE_SIZE );
      }
      // revert made changes
      return 0;
    }
    tbl_tbl->raw = LD_PHYSICAL_TABLE_ADDRESS( phys_l2table );
    // set attributes
    tbl_tbl->data.type = LD_TYPE_TABLE;
    // debug output
    #if defined( PRINT_MM_VIRT )
      DEBUG_OUTPUT( "%#"PRIx64"\r\n", tbl_tbl->raw )
    #endif
  }

  // page directory
  ld_page_table_t* tbl = ( ld_page_table_t* )(
    ( uintptr_t )LD_PHYSICAL_TABLE_ADDRESS( tbl_tbl->raw )
  );

  // debug output
  #if defined( PRINT_MM_VIRT )
    DEBUG_OUTPUT( "tbl_tbl = %p, tbl = %p\r\n", tbl_tbl, tbl )
  #endif

  // unmap temporary
  virt_unmap_temporary( ( uintptr_t )context, PAGE_SIZE );
  virt_unmap_temporary( ( uintptr_t )pmd, PAGE_SIZE );

  // return table
  return ( uintptr_t )tbl;
}

/**
 * @fn bool v7_long_map(virt_context_t*, uintptr_t, uint64_t, virt_memory_type_t, uint32_t)
 * @brief Internal v7 long descriptor mapping function
 *
 * @param ctx pointer to page context
 * @param vaddr pointer to virtual address
 * @param paddr pointer to physical address
 * @param memory memory type
 * @param page page attributes
 * @return
 */
bool v7_long_map(
  virt_context_t* ctx,
  const uintptr_t vaddr,
  const uint64_t paddr,
  const virt_memory_type_t memory,
  const uint32_t page
) {
  // debug output
  #if defined( PRINT_MM_VIRT )
    DEBUG_OUTPUT( "Mapping %#"PRIxPTR" to %#"PRIx64"\r\n", vaddr, paddr )
  #endif
  // determine page index
  uint32_t page_idx = LD_VIRTUAL_PAGE_INDEX( vaddr );
  uint64_t table_phys = v7_long_create_table( ctx, vaddr, 0 );
  // handle error
  if ( 0 == table_phys ) {
    return false;
  }

  // map temporary
  auto table = ( ld_page_table_t* )virt_map_temporary( table_phys, PAGE_SIZE );
  // check mapping
  if ( ! table ) {
    return false;
  }

  // debug output
  #if defined( PRINT_MM_VIRT )
    DEBUG_OUTPUT( "table: %p\r\n", table )
    DEBUG_OUTPUT( "tyble_phys: %#"PRIx64"\r\n", table_phys );
    DEBUG_OUTPUT(
      "table->page[ %"PRIu32" ] = %#"PRIx64"\r\n",
      page_idx,
      table->page[ page_idx ].raw
    )
  #endif

  // ensure not already mapped
  if( 0 != table->page[ page_idx ].raw ) {
    virt_unmap_temporary( ( uintptr_t )table, PAGE_SIZE );
    return false;
  }

  // debug output
  #if defined( PRINT_MM_VIRT )
    DEBUG_OUTPUT( "page physical address = %#"PRIx64"\r\n", paddr )
  #endif

  // set page
  table->page[ page_idx ].raw = LD_PHYSICAL_PAGE_ADDRESS( paddr );

  // set attributes
  table->page[ page_idx ].data.type = LD_TYPE_PAGE;
  table->page[ page_idx ].data.lower_attr_access = 1;
  // default is not executable
  table->page[ page_idx ].data.upper_attr_execute_never = 1;
  // handle executable area
  if ( page & VIRT_PAGE_TYPE_EXECUTABLE ) {
    table->page[ page_idx ].data.upper_attr_execute_never = 0;
  }
  // handle read access by setting read only
  if ( page & VIRT_PAGE_TYPE_READ ) {
    table->page[ page_idx ].data.lower_attr_access_permission =
      ( ctx->type == VIRT_CONTEXT_TYPE_KERNEL ) ? 2 : 3;
  }
  // Overwrite with read / write mapping
  if ( page & VIRT_PAGE_TYPE_WRITE ) {
    table->page[ page_idx ].data.lower_attr_access_permission =
      ( ctx->type == VIRT_CONTEXT_TYPE_KERNEL ) ? 0 : 1;
  }
  // handle memory types
  if (
    memory == VIRT_MEMORY_TYPE_DEVICE_STRONG
    || memory == VIRT_MEMORY_TYPE_DEVICE
  ) {
    // mark as outer sharable
    table->page[ page_idx ].data.lower_attr_shared = 0x1;
    // set attributes
    table->page[ page_idx ].data.lower_attr_memory_attribute =
      memory == VIRT_MEMORY_TYPE_DEVICE_STRONG ? 0 : 1;
  } else {
    // mark as outer sharable
    table->page[ page_idx ].data.lower_attr_shared =
      ( memory == VIRT_MEMORY_TYPE_NORMAL ? 0x3 : 0x1 );
    table->page[ page_idx ].data.lower_attr_memory_attribute =
      ( memory == VIRT_MEMORY_TYPE_NORMAL ? 3 : 1 );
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
      "table->page[ %"PRIu32" ].data.raw = %#"PRIx64"\r\n",
      page_idx,
      table->page[ page_idx ].raw
    )
  #endif
  // unmap temporary
  virt_unmap_temporary( ( uintptr_t )table, PAGE_SIZE );

  const uintptr_t min = virt_get_context_min_address( ctx );
  const uintptr_t frame = ( vaddr - min ) / PAGE_SIZE;
  const uint32_t index = PAGE_INDEX( frame );
  const uint32_t offset = PAGE_OFFSET( frame );
  ctx->bitmap[ index ] |= ( 1U << offset );

  // return success
  return true;
}

/**
 * @fn bool v7_long_map_random(virt_context_t*, uintptr_t, virt_memory_type_t, uint32_t)
 * @brief Internal v7 long descriptor mapping function
 *
 * @param ctx pointer to page context
 * @param vaddr pointer to virtual address
 * @param memory memory type
 * @param page page attributes
 * @return
 */
bool v7_long_map_random(
  virt_context_t* ctx,
  const uintptr_t vaddr,
  const virt_memory_type_t memory,
  const uint32_t page
) {
  // get physical address
  const uint64_t phys = phys_find_free_page( PAGE_SIZE, PHYS_MEMORY_TYPE_NORMAL );
  // handle error
  if ( INVALID_ADDRESS == phys ) {
    return false;
  }
  // map it
  return v7_long_map( ctx, vaddr, phys, memory, page );
}

/**
 * @fn uintptr_t v7_long_map_temporary(uint64_t, size_t)
 * @brief Map a physical address within temporary space
 *
 * @param paddr physical address
 * @param size size to map
 * @return
 */
uintptr_t v7_long_map_temporary( const uint64_t paddr, const size_t size ) {
  return map_temporary( paddr, size );
}

/**
 * @fn uintptr_t v7_long_map_temporary_range(uint64_t, size_t)
 * @brief Map a physical address range within temporary space ( works only with page aligned addresses )
 *
 * @param paddr physical address
 * @param size size to map
 * @return
 */
uintptr_t v7_long_map_temporary_range( const uint64_t* paddr, const size_t size ) {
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
  constexpr uint32_t table_idx_offset = LD_VIRTUAL_TABLE_INDEX( TEMPORARY_SPACE_START );
  // minimum: 1 page
  if ( 1 > page_amount ) {
    page_amount++;
  }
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
  // stop if nothing has been found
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
    uint32_t page_idx = LD_VIRTUAL_PAGE_INDEX( addr );
    uint32_t table_idx = LD_VIRTUAL_TABLE_INDEX( addr ) - table_idx_offset;
    // debug output
    #if defined( PRINT_MM_VIRT )
      DEBUG_OUTPUT(
        "addr = %#"PRIxPTR", table_idx_offset = %"PRIu32", table_idx = %"PRIu32", "
        "page_idx = %"PRIu32"\r\n",
        addr,
        table_idx_offset,
        table_idx,
        page_idx
      )
    #endif
    // get table
    auto tbl = ( ld_page_table_t* )( TEMPORARY_SPACE_START + table_idx * PAGE_SIZE );
    // debug output
    #if defined( PRINT_MM_VIRT )
      DEBUG_OUTPUT( "tbl = %p\r\n", tbl )
      DEBUG_OUTPUT(
        "tbl->page[ page_idx ].raw = %#"PRIx64"\r\n",
        tbl->page[ page_idx ].raw
      )
    #endif
    // handle it non cacheable
    // set page
    tbl->page[ page_idx ].raw = LD_PHYSICAL_PAGE_ADDRESS( paddr[ i ] );
    // set only necessary attributes
    tbl->page[ page_idx ].data.type = LD_TYPE_PAGE;
    tbl->page[ page_idx ].data.lower_attr_access = 1;
    tbl->page[ page_idx ].data.lower_attr_shared = 0x3;
    tbl->page[ page_idx ].data.lower_attr_memory_attribute = 3;
    // clean cache
    cache_clean_mva( ( uintptr_t )&tbl->page[ page_idx ], sizeof( tbl->page[ page_idx ] ) );
    // debug output
    #if defined( PRINT_MM_VIRT )
      DEBUG_OUTPUT( "tbl = %p\r\n", tbl )
      DEBUG_OUTPUT(
        "tbl->page[ page_idx ].raw = %#"PRIx64"\r\n",
        tbl->page[ page_idx ].raw
      )
    #endif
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
 * @fn bool v7_long_unmap(virt_context_t*, uintptr_t, bool)
 * @brief Internal v7 long descriptor unmapping function
 *
 * @param ctx pointer to page context
 * @param vaddr pointer to virtual address
 * @param free_phys flag to free also physical memory
 * @return
 */
bool v7_long_unmap( virt_context_t* ctx, const uintptr_t vaddr, const bool free_phys ) {
  // get page index
  const uint32_t page_idx = LD_VIRTUAL_PAGE_INDEX( vaddr );
  // get physical table
  const uint64_t table_phys = v7_long_create_table( ctx, vaddr, 0 );
  if ( 0 == table_phys ) {
    return false;
  }

  // map table for unmapping temporary
  auto const table = ( ld_page_table_t* )virt_map_temporary( table_phys, PAGE_SIZE );
  // check table
  if ( ! table ) {
    return false;
  }

  // ensure mapped
  if ( 0 == table->page[ page_idx ].raw ) {
    // unmap temporary
    virt_unmap_temporary( ( uintptr_t )table, PAGE_SIZE );
    // skip unmap
    return true;
  }

  // get physical page address
  uint64_t page = LD_PHYSICAL_PAGE_ADDRESS( table->page[ page_idx ].raw );
  // debug output
  #if defined( PRINT_MM_VIRT )
    DEBUG_OUTPUT( "page physical address = %#"PRIx64", vaddr = %#"PRIxPTR"\r\n", page, vaddr )
  #endif

  // set page table entry as invalid
  table->page[ page_idx ].raw = 0;

  // free physical page
  if ( true == free_phys ) {
    phys_free_page( page );
  }
  // unmap temporary
  virt_unmap_temporary( ( uintptr_t )table, PAGE_SIZE );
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
 * @fn void v7_long_unmap_temporary(uintptr_t, size_t)
 * @brief Unmap temporary mapped page again
 *
 * @param addr virtual temporary address
 * @param size size to unmap
 */
void v7_long_unmap_temporary( const uintptr_t addr, const size_t size ) {
  unmap_temporary( addr, size );
}

/**
 * @fn bool v7_long_set_context(virt_context_t*)
 * @brief Internal v7 long descriptor enable context function
 *
 * @param ctx context structure
 * @return
 */
bool v7_long_set_context( virt_context_t* ctx ) {
  // handle invalid
  if (
    VIRT_CONTEXT_TYPE_USER != ctx->type
    && VIRT_CONTEXT_TYPE_KERNEL != ctx->type
  ) {
    return false;
  }
  // save context
  uint64_t context = ctx->context;
  // add offset for kernel context ( TTBR1 is mapped like when there would be only
  // ttbr0, so an offset of 2 entries has to be added, because e.g. 0xc0000000 is
  // mapped at entrz 3
  if ( VIRT_CONTEXT_TYPE_KERNEL == ctx->type ) {
    // debug output
    #if defined( PRINT_MM_VIRT )
      DEBUG_OUTPUT( "TTBR1: %#"PRIx64"\r\n", context )
    #endif
    context += sizeof( uint64_t ) * 2;
    // debug output
    #if defined( PRINT_MM_VIRT )
      DEBUG_OUTPUT( "TTBR1: %#"PRIx64"\r\n", context )
    #endif
  }
  // extract low and high words
  uint32_t low = ( uint32_t )context;
  uint32_t high = ( uint32_t )( context >> 32 );
  // debug output
  #if defined( PRINT_MM_VIRT )
    DEBUG_OUTPUT( "low = %#"PRIx32", high = %#"PRIx32"\r\n", low, high )
    if ( 0 == ( context & 0x3 ) ) {
      DEBUG_OUTPUT( "ADDRESS IS 32bit aligned!\r\n" )
    }
    if ( 0 == ( context & 1 << 4 ) ) {
      DEBUG_OUTPUT( "ADDRESS IS 2^4 aligned!\r\n" )
    }
    DEBUG_OUTPUT(
      "%#"PRIx64" %% %#x = %#"PRIx64"\r\n",
      context,
      0x10,
      context % 0x10
    )
  #endif
  // user context handling
  if ( VIRT_CONTEXT_TYPE_USER == ctx->type ) {
    // debug output
    #if defined( PRINT_MM_VIRT )
      DEBUG_OUTPUT( "TTBR0: %#"PRIx64"\r\n", context )
    #endif
    // Copy page table address to cp15 ( ttbr0 )
    __asm__ __volatile__(
      "mcrr p15, 0, %0, %1, c2" : : "r" ( low ), "r" ( high ) : "memory"
    );
    // overwrite global pointer
    virt_current_user_context = ctx;
  // kernel context handling
  } else {
    // debug output
    #if defined( PRINT_MM_VIRT )
      DEBUG_OUTPUT( "TTBR1: %#"PRIx64"\r\n", context )
    #endif
    // Copy page table address to cp15 ( ttbr1 )
    __asm__ __volatile__(
      "mcrr p15, 1, %0, %1, c2" : : "r" ( low ), "r" ( high ) : "memory"
    );
    // overwrite global pointer
    virt_current_kernel_context = ctx;
  }
  // ensure ttbr write is finished
  barrier_data_sync();
  barrier_instruction_sync();
  // return success
  return true;
}

/**
 * @fn void v7_long_flush_complete(void)
 * @brief Flush context
 */
void v7_long_flush_complete( void ) {
  ttbcr_t ttbcr;

  // read ttbcr register
  __asm__ __volatile__(
    "mrc p15, 0, %0, c2, c0, 2"
    : "=r" ( ttbcr.raw )
    : : "cc"
  );
  // set split to use ttbr0 and ttbr1
  ttbcr.lpae.ttbr0_size = 1;
  ttbcr.lpae.ttbr1_size = 1;
  ttbcr.lpae.ttbr0_inner_cachability = 0;
  ttbcr.lpae.ttbr0_outer_cachability = 0;
  ttbcr.lpae.ttbr0_shareability = 0;
  ttbcr.lpae.ttbr1_inner_cachability = 0;
  ttbcr.lpae.ttbr1_outer_cachability = 0;
  ttbcr.lpae.ttbr1_shareability = 0;
  ttbcr.lpae.large_physical_address_extension = 1;
  ttbcr.lpae.ttbr0_ttbr1_asid = 0;
  // push back value with ttbcr
  __asm__ __volatile__(
    "mcr p15, 0, %0, c2, c0, 2"
    : : "r" ( ttbcr.raw )
    : "cc", "memory"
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
 * @fn void v7_long_flush_address(uintptr_t, size_t)
 * @brief Flush address in long mode
 * @param addr virtual address to flush
 * @param size memory amount
 */
void v7_long_flush_address( uintptr_t addr, size_t size ) {
  // flush specific address
  const uintptr_t end_address = addr + size;
  barrier_data_sync();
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
 * @fn bool v7_long_prepare_temporary(virt_context_t*)
 * @brief Helper to reserve temporary area for mappings
 *
 * @param ctx context structure
 * @return
 */
bool v7_long_prepare_temporary( virt_context_t* ctx ) {
  // ensure kernel for temporary and not initialized
  if (
    VIRT_CONTEXT_TYPE_KERNEL != ctx->type
    || virt_init_get()
  ) {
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
  // last physical table address
  uint64_t table_physical = 0;
  // mapped virtual table address
  uintptr_t table_virtual = TEMPORARY_SPACE_START;
  constexpr uintptr_t end = TEMPORARY_SPACE_START + TEMPORARY_SPACE_SIZE;
  // loop until end
  for ( uintptr_t v = TEMPORARY_SPACE_START; v < end; v += PAGE_SIZE ) {
    // create table if not created
    uint64_t table = v7_long_create_table( ctx, v, 0 );
    // handle error
    if ( 0 == table ) {
      return false;
    }
    // check if table has changed
    if ( table_physical != table ) {
      // map page table
      v7_long_map(
        ctx,
        table_virtual,
        table,
        VIRT_MEMORY_TYPE_NORMAL_NC,
        VIRT_PAGE_TYPE_READ | VIRT_PAGE_TYPE_WRITE
      );
      // mark as used
      const uintptr_t frame = ( table_virtual - TEMPORARY_SPACE_START ) / PAGE_SIZE;
      const uint32_t index = PAGE_INDEX( frame );
      const uint32_t offset = PAGE_OFFSET( frame );
      temporary_map_bitmap[ index ] |= 1U << offset;
      // debug output
      #if defined( PRINT_MM_VIRT )
        DEBUG_OUTPUT(
          "mapping %#"PRIx64" to %#"PRIxPTR"\r\n",
          table,
          table_virtual
        )
        DEBUG_OUTPUT(
          "table_virtual = %#"PRIxPTR", table_physical = %#"PRIx64", "
          "table = %#"PRIx64"\r\n",
          table_virtual,
          table_physical,
          table
        )
      #endif
      // increase virtual and set last physical
      table_virtual += PAGE_SIZE;
      table_physical = table;
    }
  }
  return true;
}

/**
 * @fn virt_context_t* v7_long_create_context(virt_context_type_t)
 * @brief Create context for v7 long descriptor
 *
 * @param type context type to create
 * @return
 */
virt_context_t* v7_long_create_context( virt_context_type_t type ) {
  // reserve space for context
  uint64_t ctx;
  if ( !virt_init_get() ) {
    void* tmp = aligned_alloc( PAGE_SIZE, sizeof( ld_global_page_directory_t ) );
    // handle error
    if ( ! tmp ) {
      return nullptr;
    }
    memset( tmp, 0, sizeof( ld_global_page_directory_t ) );
    ctx = ( uintptr_t )tmp;
    ctx = VIRT_2_PHYS( ctx );
  } else {
    ctx = phys_find_free_page( sizeof( ld_global_page_directory_t ), PHYS_MEMORY_TYPE_NORMAL );
    // handle error
    if ( INVALID_ADDRESS == ctx ) {
      return nullptr;
    }
  }

  // debug output
  #if defined( PRINT_MM_VIRT )
    DEBUG_OUTPUT( "type: %d, ctx: %#"PRIx64"\r\n", type, ctx )
  #endif

  // map temporary
  uintptr_t tmp = virt_map_temporary( ctx, PAGE_SIZE );
  // handle error
  if ( 0 == tmp ) {
    if ( ! virt_init_get() ) {
      free( ( void* )PHYS_2_VIRT( ctx ) );
    } else {
      phys_free_page_range( ctx, PAGE_SIZE );
    }
    return nullptr;
  }
  // initialize with zero
  memset( ( void* )tmp, 0, PAGE_SIZE );
  // unmap temporary
  virt_unmap_temporary( tmp, PAGE_SIZE );

  // create new context structure for return
  virt_context_t* context = malloc( sizeof( *context ) );
  // handle error
  if ( ! context ) {
    // free stuff
    if ( ! virt_init_get() ) {
      free( ( void* )PHYS_2_VIRT( ctx ) );
    } else {
      phys_free_page_range( ctx, PAGE_SIZE );
    }
    return nullptr;
  }

  // debug output
  #if defined( PRINT_MM_VIRT )
    DEBUG_OUTPUT( "context: %p, ctx: %#"PRIx64"\r\n", context, ctx )
  #endif

  // initialize with zero
  memset( ( void* )context, 0, sizeof( virt_context_t ) );
  // populate type and context
  context->context = ctx;
  context->type = type;
  // return blank context
  return context;
}

/**
 * @fn bool v7_long_fork_table(ld_page_table_t*, ld_page_table_t*, task_process_t*)
 * @brief Helper to fork passed page table
 *
 * @param to_fork page table to fork
 * @param forked page table to be populated
 * @param proc forked process structure
 * @return
 */
bool v7_long_fork_table(
  const ld_page_table_t* to_fork,
  ld_page_table_t* forked,
  task_process_t* proc
) {
  // copy pages with content
  for ( size_t page_idx = 0; page_idx < 512; page_idx++ ) {
    // just copy value if not mapped
    if( 0 == to_fork->page[ page_idx ].raw ) {
      forked->page[ page_idx ].raw = to_fork->page[ page_idx ].raw;
      continue;
    }
    // get mapped address
    const uint64_t phys_to_fork = LD_PHYSICAL_PAGE_ADDRESS( to_fork->page[ page_idx ].raw );
    // handle phys memory is shared
    if ( shared_memory_phys_is_shared( proc, phys_to_fork ) ) {
      // copy completely
      forked->page[ page_idx ].raw = to_fork->page[ page_idx ].raw;
      // skip forking logic
      continue;
    }
    // find new page for fork
    const uint64_t phys_forked = phys_find_free_page( PAGE_SIZE, PHYS_MEMORY_TYPE_NORMAL );
    if ( INVALID_ADDRESS == phys_forked ) {
      return false;
    }
    // map both pages temporarily
    const uintptr_t page_to_fork = virt_map_temporary( phys_to_fork, PAGE_SIZE );
    if ( ! page_to_fork ) {
      return false;
    }
    const uintptr_t page_forked = virt_map_temporary( phys_forked, PAGE_SIZE );
    if ( ! page_forked ) {
      virt_unmap_temporary( page_to_fork, PAGE_SIZE );
      return false;
    }
    // copy content
    memcpy( ( void* )page_forked, ( const void* )page_to_fork, PAGE_SIZE );
    // copy attributes completely
    memcpy(
      &forked->page[ page_idx ],
      &to_fork->page[ page_idx ],
      sizeof( ld_context_page_t )
    );
    // erase old address and set new one
    forked->page[ page_idx ].data.output_address = 0;
    forked->page[ page_idx ].raw |= LD_PHYSICAL_PAGE_ADDRESS( phys_forked );

    // unmap again
    virt_unmap_temporary( page_to_fork, PAGE_SIZE );
    virt_unmap_temporary( page_forked, PAGE_SIZE );
  }
  // return success
  return true;
}

/**
 * @fn bool v7_long_fork_middle_directory(ld_middle_page_directory*, ld_middle_page_directory*, task_process_t*)
 * @brief Helper to fork passed middle page directory
 *
 * @param to_fork middle page directory to fork
 * @param forked middle page directory to be populated
 * @param proc forked process structure
 * @return
 */
bool v7_long_fork_middle_directory(
  const ld_middle_page_directory* to_fork,
  ld_middle_page_directory* forked,
  task_process_t* proc
) {
  // loop and duplicate page tables
  for ( size_t tbl_idx = 0; tbl_idx < 512; tbl_idx++ ) {
    // break if not mapped
    if ( 0 == to_fork->table[ tbl_idx ].raw ) {
      continue;
    }

    // get new physical table
    uint64_t tbl_tbl_phys_forked = get_new_table( 0 );
    if ( 0 == tbl_tbl_phys_forked ) {
      return false;
    }

    #if defined( PRINT_MM_VIRT )
      DEBUG_OUTPUT(
        "tbl_tbl_phys_forked = %#"PRIx64", "
        "LD_PHYSICAL_TABLE_ADDRESS( to_fork->table[ tbl_idx ].raw ) = %#"PRIx64"\r\n",
        tbl_tbl_phys_forked,
        LD_PHYSICAL_TABLE_ADDRESS( to_fork->table[ tbl_idx ].raw ) )
    #endif

    // copy all attributes
    memcpy( &forked->table[ tbl_idx ], &to_fork->table[ tbl_idx ], sizeof( ld_context_table_level2_t ) );
    // erase old address and set new one
    forked->table[ tbl_idx ].data.next_level_table = 0;
    forked->table[ tbl_idx ].raw |= LD_PHYSICAL_TABLE_ADDRESS( tbl_tbl_phys_forked );

    // map both page directories temporarily
    auto const tbl_to_fork = ( ld_page_table_t* )virt_map_temporary( LD_PHYSICAL_TABLE_ADDRESS( to_fork->table[ tbl_idx ].raw ), PAGE_SIZE );
    if ( ! tbl_to_fork ) {
      return false;
    }
    auto const tbl_forked = ( ld_page_table_t* )virt_map_temporary( LD_PHYSICAL_TABLE_ADDRESS( forked->table[ tbl_idx ].raw ), PAGE_SIZE );
    if ( ! tbl_forked ) {
      virt_unmap_temporary( ( uintptr_t )tbl_to_fork, PAGE_SIZE );
      return false;
    }

    // fork table content
    if ( ! v7_long_fork_table( tbl_to_fork, tbl_forked, proc ) ) {
      virt_unmap_temporary( ( uintptr_t )tbl_to_fork, PAGE_SIZE );
      virt_unmap_temporary( ( uintptr_t )tbl_forked, PAGE_SIZE );
      return false;
    }

    // unmap again
    virt_unmap_temporary( ( uintptr_t )tbl_to_fork, PAGE_SIZE );
    virt_unmap_temporary( ( uintptr_t )tbl_forked, PAGE_SIZE );
  }
  // return success
  return true;
}

/**
 * @fn bool v7_long_fork_global_directory(ld_global_page_directory_t*, ld_global_page_directory_t*, task_process_t*)
 * @brief Helper to fork passed global page directory
 *
 * @param to_fork global page directory to fork
 * @param forked global page directory to be populated
 * @param proc forked process structure
 * @return
 */
bool v7_long_fork_global_directory(
  const ld_global_page_directory_t* to_fork,
  ld_global_page_directory_t* forked,
  task_process_t* proc
) {
  for ( size_t gpd_idx = 0; gpd_idx < 512; gpd_idx++ ) {
    // get middle table
    const ld_context_table_level1_t* pmd_tbl_to_fork = &to_fork->table[ gpd_idx ];
    ld_context_table_level1_t* pmd_tbl_forked = &forked->table[ gpd_idx ];
    // get middle directory to fork
    const uint64_t pmd_phys_to_fork = LD_PHYSICAL_TABLE_ADDRESS( pmd_tbl_to_fork->raw );
    // skip if not mapped!
    if ( 0 == pmd_phys_to_fork ) {
      continue;
    }

    // create page table
    const uint64_t pmd_phys_forked = get_new_table( 0 );
    // handle not enough memory
    if ( 0 == pmd_phys_forked ) {
      return false;
    }

    // copy all attributes
    memcpy( pmd_tbl_forked, pmd_tbl_to_fork, sizeof( ld_context_table_level1_t ) );
    // erase old address and set new one
    pmd_tbl_forked->data.next_level_table = 0;
    pmd_tbl_forked->raw |= LD_PHYSICAL_TABLE_ADDRESS( pmd_phys_forked );

    // map both temporarily
    auto const pmd_to_fork = ( ld_middle_page_directory* )virt_map_temporary( LD_PHYSICAL_TABLE_ADDRESS( pmd_phys_to_fork ), PAGE_SIZE );
    if ( ! pmd_to_fork ) {
      return false;
    }
    auto const pmd_forked = ( ld_middle_page_directory* )virt_map_temporary( LD_PHYSICAL_TABLE_ADDRESS( pmd_tbl_forked->raw ), PAGE_SIZE );
    if ( ! pmd_forked ) {
      virt_unmap_temporary( ( uintptr_t )pmd_to_fork, PAGE_SIZE );
      return false;
    }
    // prepare new table
    memset( pmd_forked, 0, PAGE_SIZE );

    // fork middle directory
    if ( ! v7_long_fork_middle_directory( pmd_to_fork, pmd_forked, proc ) ) {
      virt_unmap_temporary( ( uintptr_t )pmd_to_fork, PAGE_SIZE );
      virt_unmap_temporary( ( uintptr_t )pmd_forked, PAGE_SIZE );
      return false;
    }

    // unmap again
    virt_unmap_temporary( ( uintptr_t )pmd_to_fork, PAGE_SIZE );
    virt_unmap_temporary( ( uintptr_t )pmd_forked, PAGE_SIZE );
  }
  // return success
  return true;
}

/**
 * @fn virt_context_t* v7_long_fork_context(virt_context_t*, task_process_t*)
 * @brief Fork virtual context with long page address extension
 *
 * @param ctx context to fork
 * @param proc forked process structure
 * @return forked context or nullptr
 */
virt_context_t* v7_long_fork_context( const virt_context_t* ctx, task_process_t* proc ) {
  // create new context
  virt_context_t* forked = virt_create_context( ctx->type );
  if ( ! forked ) {
    return nullptr;
  }
  memcpy( forked->bitmap, ctx->bitmap, ctx->bitmap_length );
  forked->bitmap_length = ctx->bitmap_length;

  // map passed context temporarily
  const uintptr_t ctx_to_fork = virt_map_temporary( ctx->context, PAGE_SIZE );
  // handle error
  if ( 0 == ctx_to_fork ) {
    assert( virt_destroy_context( forked, false ) )
    return nullptr;
  }
  // map new context temporarily
  const uintptr_t ctx_forked = virt_map_temporary( forked->context, PAGE_SIZE );
  // handle error
  if ( 0 == ctx_forked ) {
    virt_unmap_temporary( ctx_to_fork, PAGE_SIZE );
    assert( virt_destroy_context( forked, false ) )
    return nullptr;
  }
  // clear page
  memset( ( void* )ctx_forked, 0, PAGE_SIZE );

  // kickstart forking
  if ( ! v7_long_fork_global_directory(
    ( ld_global_page_directory_t* )ctx_to_fork,
    ( ld_global_page_directory_t* )ctx_forked,
    proc
  ) ) {
    virt_unmap_temporary( ctx_to_fork, PAGE_SIZE );
    virt_unmap_temporary( ctx_forked, PAGE_SIZE );
    assert( virt_destroy_context( forked, false ) )
    return nullptr;
  }

  // unmap temporary
  virt_unmap_temporary( ctx_to_fork, PAGE_SIZE );
  virt_unmap_temporary( ctx_forked, PAGE_SIZE );

  return forked;
}

/**
 * @fn void v7_long_destroy_table(ld_page_table_t*)
 * @brief Helper to destroy passed page table
 *
 * @param table
 *
 * @todo test implementation by stepping with gdb
 */
void v7_long_destroy_table( ld_page_table_t* table ) {
  // copy pages with content
  for ( size_t page_idx = 0; page_idx < 512; page_idx++ ) {
    // just copy value if not mapped
    if( 0 == table->page[ page_idx ].raw ) {
      continue;
    }
    // get mapped address
    uint64_t phys_to_destroy = LD_PHYSICAL_PAGE_ADDRESS(
      table->page[ page_idx ].raw
    );
    // free space
    phys_free_page( phys_to_destroy );
    // unset table entry
    table->page[ page_idx ].raw = 0;
  }
}

/**
 * @fn bool v7_long_destroy_middle_directory(ld_middle_page_directory*)
 * @brief Helper to destroy passed middle directory
 *
 * @param dir
 * @return
 *
 * @todo test implementation by stepping with gdb
 */
bool v7_long_destroy_middle_directory( ld_middle_page_directory* dir ) {
  // loop and duplicate page tables
  for ( size_t tbl_idx = 0; tbl_idx < 512; tbl_idx++ ) {
    // break if not mapped
    if ( 0 == dir->table[ tbl_idx ].raw ) {
      continue;
    }
    uint64_t phys_table = LD_PHYSICAL_TABLE_ADDRESS( dir->table[ tbl_idx ].raw );
    // map table temporarily
    ld_page_table_t* tbl_to_destroy = ( ld_page_table_t* )virt_map_temporary(
      phys_table, PAGE_SIZE );
    if ( ! tbl_to_destroy ) {
      return false;
    }
    // destroy table content
    v7_long_destroy_table( tbl_to_destroy );
    // unmap again
    virt_unmap_temporary( ( uintptr_t )tbl_to_destroy, PAGE_SIZE );
    // free page
    phys_free_page( phys_table );
    // set table to invalid
    dir->table[ tbl_idx ].raw = 0;
  }
  // return success
  return true;
}

/**
 * @fn bool v7_long_destroy_global_directory(ld_global_page_directory_t*)
 * @brief Helper to destroy passed global page directory
 *
 * @param dir
 * @return
 *
 * @todo test implementation by stepping with gdb
 */
bool v7_long_destroy_global_directory( ld_global_page_directory_t* dir ) {
  for ( size_t gpd_idx = 0; gpd_idx < 512; gpd_idx++ ) {
    // get middle table
    ld_context_table_level1_t* pmd_tbl_to_destroy = &dir->table[ gpd_idx ];
    // get middle directory to fork
    uint64_t pmd_phys_to_destroy = LD_PHYSICAL_TABLE_ADDRESS( pmd_tbl_to_destroy->raw );
    // skip if not mapped!
    if ( 0 == pmd_phys_to_destroy ) {
      continue;
    }
    // map temporarily
    ld_middle_page_directory* pmd_to_destroy = ( ld_middle_page_directory* )
      virt_map_temporary( pmd_phys_to_destroy, PAGE_SIZE );
    if ( ! pmd_to_destroy ) {
      return false;
    }
    // destroy middle directory
    if ( ! v7_long_destroy_middle_directory( pmd_to_destroy ) ) {
      virt_unmap_temporary( ( uintptr_t )pmd_to_destroy, PAGE_SIZE );
      return false;
    }
    // unmap again
    virt_unmap_temporary( ( uintptr_t )pmd_to_destroy, PAGE_SIZE );
    // free page
    phys_free_page( pmd_phys_to_destroy );
    // set to invalid
    dir->table[ gpd_idx ].raw = 0;
  }
  // return success
  return true;
}

/**
 * @fn bool v7_long_destroy_context(virt_context_t*, bool)
 * @brief Destroy context for v7 long descriptor
 *
 * @param ctx
 * @param unmap_only
 * @return
 *
 * @todo test implementation by stepping with gdb
 */
bool v7_long_destroy_context( virt_context_t* ctx, bool unmap_only ) {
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
  ld_global_page_directory_t* ctx_mapped = ( ld_global_page_directory_t* )
    virt_map_temporary( ctx->context, PAGE_SIZE );
  if ( ! ctx_mapped  ) {
    return false;
  }
  // destroy global directory
  if ( ! v7_long_destroy_global_directory( ctx_mapped ) ) {
    virt_unmap_temporary( ( uintptr_t )ctx_mapped, PAGE_SIZE );
    return false;
  }
  // unmap directory
  virt_unmap_temporary( ( uintptr_t )ctx_mapped, PAGE_SIZE );
  // free up context
  if ( ! unmap_only ) {
    // free physical page range
    phys_free_page_range( ctx->context, PAGE_SIZE );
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
 * @fn void v7_long_prepare(void)
 * @brief Method to prepare
 */
void v7_long_prepare( void ) {
  // populate mair0
  uint32_t mair0 =
    /*0x00u << 0 // device nGnRnE / strongly ordered
    |*/ 0x04u << 8 // device nGnRE
    | 0x44u << 16 // normal non cacheable
    | 0xffu << 24; // normal
  // populate mair 0 and mair 1
  __asm__ __volatile__(
    "mcr p15, 0, %0, c10, c2, 0"
    :: "r" ( mair0 )
    : "memory"
  );
  __asm__ __volatile__(
    "mcr p15, 0, %0, c10, c2, 1"
    :: "r" ( mair0 )
    : "memory"
  );
  // debug output
  #if defined( PRINT_MM_VIRT )
    DEBUG_OUTPUT( "mair0 = %#"PRIx32"\r\n", mair0 )
    DEBUG_OUTPUT( "mair1 = %#"PRIx32"\r\n", mair0 )
  #endif
}

/**
 * @fn bool v7_long_is_mapped_in_context(virt_context_t*, uintptr_t)
 * @brief Checks whether address is mapped or not
 *
 * @param ctx
 * @param addr
 * @return
 */
bool v7_long_is_mapped_in_context( virt_context_t* ctx, uintptr_t addr ) {
  // get page index
  uint32_t page_idx = LD_VIRTUAL_PAGE_INDEX( addr );
  bool mapped = false;

  // determine page index
  uint64_t table_phys = v7_long_create_table( ctx, addr, 0 );
  if ( 0 == table_phys ) {
    return false;
  }

  // map temporary
  ld_page_table_t* table = ( ld_page_table_t* )virt_map_temporary(
    table_phys, PAGE_SIZE );
  // handle error
  if ( ! table ) {
    return false;
  }

  // debug output
  #if defined( PRINT_MM_VIRT )
    DEBUG_OUTPUT( "table: %p\r\n", table )
    DEBUG_OUTPUT(
      "table->page[ %"PRIu32" ].raw = %#"PRIx64"\r\n",
      page_idx,
      table->page[ page_idx ].raw
    )
  #endif

  // switch flag to true if mapped
  if ( 0 != table->page[ page_idx ].raw ) {
    mapped = true;
  }

  // unmap temporary
  virt_unmap_temporary( ( uintptr_t )table, PAGE_SIZE );

  // return flag
  return mapped;
}

/**
 * @fn uint64_t v7_long_get_mapped_address_in_context(virt_context_t*, uintptr_t)
 * @brief Get mapped physical address
 *
 * @param ctx
 * @param addr
 * @return
 */
uint64_t v7_long_get_mapped_address_in_context(
  virt_context_t* ctx,
  const uintptr_t addr
) {
  // handle temporary area
  if ( addr >= TEMPORARY_SPACE_START && addr < TEMPORARY_SPACE_START + TEMPORARY_SPACE_SIZE ) {
    return get_temporary_mapping( addr );
  }
  // get page index
  uint32_t page_idx = LD_VIRTUAL_PAGE_INDEX( addr );
  uint64_t phys;
  // determine page index
  const uint64_t table_phys = v7_long_create_table( ctx, addr, 0 );
  if ( 0 == table_phys ) {
    #if defined( PRINT_MM_VIRT )
      DEBUG_OUTPUT( "Unable to get table!\r\n" )
    #endif
    return INVALID_ADDRESS;
  }

  // map temporary
  auto table = ( ld_page_table_t* )virt_map_temporary( table_phys, PAGE_SIZE );
  // handle error
  if ( ! table ) {
    #if defined( PRINT_MM_VIRT )
      DEBUG_OUTPUT( "Unable to map table temporarily!\r\n" )
    #endif
    return INVALID_ADDRESS;
  }
  // handle not mapped
  if ( 0 == table->page[ page_idx ].raw ) {
    #if defined( PRINT_MM_VIRT )
      DEBUG_OUTPUT( "Address not mapped!\r\n" )
    #endif
    return INVALID_ADDRESS;
  }

  // debug output
  #if defined( PRINT_MM_VIRT )
    DEBUG_OUTPUT( "table: %p\r\n", table )
    DEBUG_OUTPUT(
      "table->page[ %"PRIu32" ].raw = %#"PRIx64"\r\n",
      page_idx,
      table->page[ page_idx ].raw
    )
  #endif
  // get mapped address
  phys = LD_PHYSICAL_PAGE_ADDRESS( table->page[ page_idx ].raw );
  // unmap temporary
  virt_unmap_temporary( ( uintptr_t )table, PAGE_SIZE );

  // return physical address
  return phys;
}

/**
 * @fn uintptr_t v7_long_prefetch_fault_address(void)
 * @brief Get prefetch fault address
 *
 * @return
 */
uintptr_t v7_long_prefetch_fault_address( void ) {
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
 * @fn uintptr_t v7_long_prefetch_status(void)
 * @brief Get prefetch status
 *
 * @return
 */
uintptr_t v7_long_prefetch_status( void ) {
  // variable for faulting address
  uintptr_t fault_status;
  // get faulting address
  __asm__ __volatile__(
    "mrc p15, 0, %0, c5, c0, 1" : "=r" ( fault_status ) : : "cc"
  );
  // extract fault status
  fault_status = fault_status & 0x1f;
  // return fault
  return fault_status;
}

/**
 * @fn uintptr_t v7_long_data_fault_address(void)
 * @brief Get data fault address
 *
 * @return
 */
uintptr_t v7_long_data_fault_address( void ) {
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
 * @fn uintptr_t v7_long_data_status(void)
 * @brief Get data fault status
 *
 * @return
 */
uintptr_t v7_long_data_status( void ) {
  // variable for faulting address
  uintptr_t fault_status;
  // get faulting address
  __asm__ __volatile__(
    "mrc p15, 0, %0, c5, c0, 0" : "=r" ( fault_status ) : : "cc"
  );
  // extract fault status
  fault_status = fault_status & 0x1f;
  // return fault
  return fault_status;
}
