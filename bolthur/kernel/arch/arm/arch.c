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

#include "../../arch.h"
#include "barrier.h"
#include "../../interrupt.h"
#include "../../lib/stdint.h"

/**
 * @fn void arch_init(void)
 * @brief Method to initialize architecture related code
 */
void arch_init( void ) {
  // execute sub arch
  arch_sub_init();
}

/**
 * @fn void arch_halt(void)
 * @brief Halt and wait for interrupt
 */
__no_stack_protector
void arch_halt( void ) {
  barrier_data_sync();
  __asm__ __volatile__( "wfi" ::: "memory" );
  uint32_t mask = interrupt_enable();
  barrier_instruction_sync();
  interrupt_restore( mask );
}
