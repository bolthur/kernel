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

#ifndef _LIST_H
#define _LIST_H

#include <stdint.h>
#include <stddef.h>

#define LIST_INVALID_DATA ( ( uint64_t )-1 )

// forward declaration
typedef struct list_item list_item_t;
typedef struct list_manager list_manager_t;

typedef int32_t ( * list_lookup_func_t )(
  const list_item_t* a,
  uint64_t data
);
typedef void ( * list_cleanup_func_t )( list_item_t* );
typedef bool ( * list_insert_func_t )( list_manager_t*, uint64_t );

// generic list item
struct list_item {
  uint64_t data;
  list_item_t* previous;
  list_item_t* next;
};

struct list_manager {
  list_item_t* first;
  list_item_t* last;
  list_lookup_func_t lookup;
  list_cleanup_func_t cleanup;
  list_insert_func_t insert;
};

list_manager_t* list_construct( list_lookup_func_t, list_cleanup_func_t, list_insert_func_t );
void list_destruct( list_manager_t* );
bool list_empty( list_manager_t* );
list_item_t* list_item_create( uint64_t );
void list_print( list_manager_t* );

list_item_t* list_lookup_data( list_manager_t*, uint64_t );
list_item_t* list_lookup_item( list_manager_t*, const list_item_t* );
list_item_t* list_push_front_data( list_manager_t*, uint64_t );
list_item_t* list_push_back_data( list_manager_t*, uint64_t );
bool list_push_after_data( struct list_manager*, uint64_t, uint64_t );
uint64_t list_pop_front_data( list_manager_t* );
uint64_t list_pop_back_data( list_manager_t* );
uint64_t list_peek_front_data( list_manager_t* );
uint64_t list_peek_back_data( list_manager_t* );
bool list_insert_data( list_manager_t*, uint64_t );
list_item_t* list_insert_data_before( list_manager_t*, list_item_t*, uint64_t );
list_item_t* list_insert_item_before( list_manager_t*, list_item_t*, list_item_t* );
list_item_t* list_insert_item_after( list_manager_t*, list_item_t*, list_item_t* );
bool list_remove_item( list_manager_t*, list_item_t*, bool );
bool list_remove_data( list_manager_t*, uint64_t, bool );
size_t list_count_item( const list_manager_t* );
list_item_t* list_get_item_at_pos( const list_manager_t*, size_t );

int32_t list_default_lookup( const list_item_t*, uint64_t );
void list_default_cleanup( list_item_t* );
bool list_default_insert( list_manager_t*, uint64_t );

#endif
