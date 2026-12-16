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

#ifndef _TIMER_H
#define _TIMER_H

#include <stddef.h>

#define TIMER_INTERRUPT_FREQUENCY 1000

typedef struct task_thread task_thread_t;

typedef struct {
  uint64_t id;
  uint64_t expire;
  task_thread_t* thread;
  bool handled;
  size_t rpc;
  bool interruptable;
} timer_callback_entry_t;

void timer_init( void );
void timer_platform_init( void );
uint32_t timer_get_frequency( void );
uint32_t timer_get_interval( void );
bool timer_missed_interrupt( void );

uint64_t timer_generate_id( void );
timer_callback_entry_t* timer_register_callback( task_thread_t*, size_t, uint64_t, bool );
bool timer_unregister_callback( uint64_t );
void timer_handle_callback( const void* );
void timer_handle_vruntime( const void* );
void timer_increase_vruntime( task_thread_t* );
uint64_t timer_get_current_tick_value( void );
uint64_t timer_get_elapsed_since_last_interrupt( void );
uint64_t timer_get_nano_seconds( void );

#endif
