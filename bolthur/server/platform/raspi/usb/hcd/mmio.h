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

#ifndef _MMIO_H
#define _MMIO_H

#include "barrier.h"

bool mmio_init( void );

extern void* mmio_start;

/**
 * @fn uint32_t mmio_read(uintptr_t)
 * @brief Perform single mmio read
 *
 * @param address
 * @return
 */
[[maybe_unused]] __no_stack_protector __attribute__((always_inline))
static inline uint32_t mmio_read( const uintptr_t address ) {
  const uint32_t value = *( volatile uint32_t* )( ( uintptr_t )mmio_start + address );
  barrier_dmb();
  return value;
}

/**
 * @fn void mmio_write(uintptr_t, uint32_t)
 * @brief Perform single mmio write
 *
 * @param address
 * @param data
 */
[[maybe_unused]] __no_stack_protector __attribute__((always_inline))
static inline void mmio_write( const uintptr_t address, const uint32_t data ) {
  barrier_dmb();
  *( volatile uint32_t* )( ( uintptr_t )mmio_start + address )  = data;
  barrier_dmb();
  barrier_isb();
}

#endif //_MMIO_H
