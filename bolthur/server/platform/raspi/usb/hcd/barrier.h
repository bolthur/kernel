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

#ifndef _BARRIER_H
#define _BARRIER_H

/**
 * @fn void barrier_dmb(void)
 * @brief data memory barrier
 */
[[maybe_unused]] __no_stack_protector __attribute__((always_inline))
static inline void barrier_dmb( void ) {
  #if defined( BCM2708 )
    __asm__ __volatile__ (
      "mcr p15, #0, %[zero], c7, c10, #5"
      : : [ zero ] "r" ( 0 )
      : "memory"
    );
  #else
    __asm__ __volatile__ ( "dmb sy" ::: "memory" );
  #endif
}

/**
 * @fn void barrier_dsb(void)
 * @brief data synchronization barrier
 */
[[maybe_unused]] __no_stack_protector __attribute__((always_inline))
static inline void barrier_dsb( void ) {
  #if defined( BCM2708 )
    __asm__ __volatile__ (
      "mcr p15, #0, %[zero], c7, c10, #4"
      : : [ zero ] "r" ( 0 )
      : "memory"
    );
  #else
    __asm__ __volatile__ ( "dsb sy" ::: "memory" );
  #endif
}


/**
 * @fn void barrier_isb(void)
 * @brief instruction synchronization barrier
 */
[[maybe_unused]] __no_stack_protector __attribute__((always_inline))
static inline void barrier_isb( void ) {
  #if defined( BCM2708 )
    __asm__ __volatile__ (
      "mcr p15, #0, %[zero], c7, c5, #4"
      : : [ zero ] "r" ( 0 )
      : "memory"
    );
  #else
    __asm__ __volatile__ ( "isb" ::: "memory" );
  #endif
}


#endif
