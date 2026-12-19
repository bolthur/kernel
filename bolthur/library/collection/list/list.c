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

#include <string.h>
#include <stdlib.h>
#include <stdio.h>
#include <inttypes.h>
#include "list.h"

/**
 * @fn int32_t list_default_lookup(const list_item_t*, const uint64_t)
 * @brief Default lookup if not passed during creation
 * @param a
 * @param b
 * @return int32_t
 */
int32_t list_default_lookup( const list_item_t* a, const uint64_t b ) {
  return a->data == b ? 0 : 1;
}

/**
 * @fn void list_default_cleanup(list_item_t*)
 * @brief Default cleanup if not passed during creation
 * @param a
 */
void list_default_cleanup( list_item_t* a ) {
  // free current element
  free( a );
}

/**
 * @fn bool list_default_insert(list_manager_t*, uint64_t)
 * @brief Default insert callback
 * @param list
 * @param data
 * @return
 */
bool list_default_insert( list_manager_t* list, const uint64_t data ) {
  return list_push_back_data( list, data );
}

/**
 * @fn list_manager_t list_construct*(list_lookup_func_t, list_cleanup_func_t, list_insert_func_t)
 * @brief Method to construct list
 * @param lookup lookup callback
 * @param cleanup cleanup callback
 * @param insert insert callback
 * @return list_manager_t* pointer to created list
 */
list_manager_t* list_construct(
  const list_lookup_func_t lookup,
  const list_cleanup_func_t cleanup,
  const list_insert_func_t insert
) {
  // allocate list
  list_manager_t* list = malloc( sizeof( list_manager_t ) );
  // handle error
  if ( !list ) {
    return nullptr;
  }
  // overwrite with zero
  memset( ( void* )list, 0, sizeof( list_manager_t ) );

  // preset elements
  list->first = nullptr;
  list->last = nullptr;
  // lookup function
  if ( lookup ) {
    list->lookup = lookup;
  } else {
    list->lookup = list_default_lookup;
  }
  // cleanup function
  if ( cleanup ) {
    list->cleanup = cleanup;
  } else {
    list->cleanup = list_default_cleanup;
  }
  // insert function
  if ( insert ) {
    list->insert = insert;
  } else {
    list->insert = list_default_insert;
  }

  // return created list
  return list;
}

/**
 * @fn void list_destruct(list_manager_t*)
 * @brief Method to destruct list
 * @param list list to use
 * @todo check whether that works correctly
 */
void list_destruct( list_manager_t* list ) {
  // check parameter
  if ( !list ) {
    return;
  }
  // populate current
  list_item_t* current = list->first;
  // loop through list until end
  while ( current ) {
    // get next element
    list_item_t* next = current->next;
    // additional cleanup
    list->cleanup( current );
    // overwrite current with next
    current = next;
  }

  // finally, free list
  free( list );
}

/**
 * @fn bool list_empty(list_manager_t*)
 * @brief Method checks for list is empty
 * @param list
 * @return true empty list
 * @return false at least one item
 */
bool list_empty( list_manager_t* list ) {
  // check parameter
  if ( !list ) {
    return true;
  }

  // check first and last item
  if ( !list->first && !list->last ) {
    // list empty
    return true;
  }

  // list not empty
  return false;
}

/**
 * @fn list_item_t list_lookup_data*(list_manager_t*, uint64_t)
 * @brief Search a list item by data
 * @param list list to lookup
 * @param data data to find
 * @return list_item_t*
 */
list_item_t* list_lookup_data( list_manager_t* list, const uint64_t data ) {
  // check parameter
  if ( !list ) {
    return nullptr;
  }
  // populate current
  list_item_t* current = list->first;
  // loop through list until end
  while ( current ) {
    if ( 0 == list->lookup( current, data ) ) {
      return current;
    }
    // check next one
    current = current->next;
  }
  // return not found
  return nullptr;
}

/**
 * @fn list_item_t list_lookup_item*(list_manager_t*, const list_item_t*)
 * @brief Search a list item by item
 * @param list list to lookup
 * @param item item to find
 * @return list_item_t*
 */
list_item_t* list_lookup_item( list_manager_t* list, const list_item_t* item ) {
  // check parameter
  if ( !list ) {
    return nullptr;
  }
  // populate current
  list_item_t* current = list->first;
  // loop through list until end
  while ( current ) {
    if ( item == current ) {
      return current;
    }
    // check next one
    current = current->next;
  }
  // return not found
  return nullptr;
}

/**
 * @fn list_item_t list_item_create*(uint64_t)
 * @brief Helper for creating a list node
 * @param data data to populate
 * @return list_item_t* pointer to created node
 */
list_item_t* list_item_create( const uint64_t data ) {
  // allocate new node
  list_item_t* node = malloc( sizeof( list_item_t ) );
  // check malloc result
  if ( ! node ) {
    return nullptr;
  }
  // populate created node
  node->next = nullptr;
  node->previous = nullptr;
  node->data = data;
  // return created node
  return node;
}

/**
 * @fn void list_peek_front_data*(list_manager_t*)
 * @brief Method to get element from list like pop without removal
 * @param list list to use
 * @return uint64_t data of first element or nullptr if empty
 */
uint64_t list_peek_front_data( list_manager_t* list ) {
  // handle invalid parameter or empty
  if ( ! list || ! list->first ) {
    return LIST_INVALID_DATA;
  }
  // return first element data
  return list->first->data;
}

/**
 * @fn void list_peek_back_data*(list_manager_t*)
 * @brief Method to get element from list like pop without removal
 * @param list list to use
 * @return uint64_t data of first element or nullptr if empty
 */
uint64_t list_peek_back_data( list_manager_t* list ) {
  // handle invalid parameter or empty
  if ( ! list || ! list->last ) {
    return LIST_INVALID_DATA;
  }
  // return data of first element
  return list->last->data;
}

/**
 * @fn void list_pop_front_data*(list_manager_t*)
 * @brief Method to pop element from list
 * @param list list to use
 * @return uint64_t data of first element or nullptr if empty
 */
uint64_t list_pop_front_data( list_manager_t* list ) {
  // handle invalid parameter or empty
  if ( ! list || ! list->first ) {
    return LIST_INVALID_DATA;
  }
  // get first element
  list_item_t* first = list->first;
  // cache data of first element
  const uint64_t data = first->data;
  // set first to next
  list->first = list->first->next;
  if ( list->first ) {
    list->first->previous = nullptr;
  } else {
    list->last = nullptr;
  }
  // free first element
  free( first );
  // return set data
  return data;
}

/**
 * @fn void list_pop_back_data*(list_manager_t*)
 * @brief Method to pop element from list
 * @param list the list to use
 * @return uint64_t data of first element or nullptr if empty
 */
uint64_t list_pop_back_data( list_manager_t* list ) {
  // handle invalid parameter or empty
  if ( ! list || ! list->last ) {
    return LIST_INVALID_DATA;
  }
  // get last element
  list_item_t* last = list->last;
  // cache data of first element
  const uint64_t data = last->data;
  // change last to previous
  list->last = list->last->previous;
  if ( list->last ) {
    list->last->next = nullptr;
  } else {
    list->first = nullptr;
  }
  // free first element
  free( last );
  // return set data
  return data;
}

/**
 * @fn void list_print(list_manager_t*)
 * @brief Method to print list
 * @param list list to use
 */
void list_print( list_manager_t* list ) {
  // handle invalid
  if ( !list ) {
    return;
  }
  // populate current
  const list_item_t* current = list->first;
  // loop through list until end
  while ( current ) {
    printf( "list->data = %"PRIu64"\r\n", current->data );
    // get next element
    current = current->next;
  }
}

/**
 * @fn list_item_t* list_push_front_data(list_manager_t*, uint64_t)
 * @brief Method to push node with data into list
 * @param list list to use
 * @param data data to push into list
 * @return true
 * @return false
 */
list_item_t* list_push_front_data( list_manager_t* list, const uint64_t data ) {
  // handle invalid parameter
  if ( ! list || LIST_INVALID_DATA == data ) {
    return nullptr;
  }
  // create new node
  list_item_t* node = list_item_create( data );
  // handle error
  if ( ! node ) {
    return nullptr;
  }
  // cache first item
  list_item_t* const first = list->first;
  // set previous and next of node
  node->previous = nullptr;
  node->next = first;
  // set either previous of first or last of list to node
  if ( first ) {
    first->previous = node;
  } else {
    list->last = node;
  }
  // set first element
  list->first = node;
  // return node
  return node;
}

/**
 * @fn list_item_t* list_push_back_data(list_manager_t*, uint64_t)
 * @brief Method to push node with data into list
 * @param list list to use
 * @param data data to push into list
 * @return
 */
list_item_t* list_push_back_data( list_manager_t* list, const uint64_t data ) {
  // handle invalid parameter
  if ( ! list || LIST_INVALID_DATA == data ) {
    return nullptr;
  }
  // create new node
  list_item_t* node = list_item_create( data );
  // handle error
  if ( ! node ) {
    return nullptr;
  }
  // cache last
  list_item_t* const last = list->last;
  // set next and previous
  node->previous = last;
  node->next = nullptr;
  // set either next of last or first to node
  if ( last ) {
    last->next = node;
  } else {
    list->first = node;
  }
  // set last
  list->last = node;
  // return node
  return node;
}

/**
 * @fn bool list_push_after_data(struct list_manager*, uint64_t, uint64_t)
 * @brief Function to insert data after data element if found
 * @param list list to manipulate
 * @param after data where new data shall be added as next
 * @param data data to be added
 * @return
 */
bool list_push_after_data(
  struct list_manager* list,
  const uint64_t after,
  const uint64_t data
) {
  // handle invalid parameter
  if ( ! list || LIST_INVALID_DATA == data || LIST_INVALID_DATA == after ) {
    return false;
  }
  // get item where to insert
  list_item_t* after_item = list_lookup_data( list, after );
  // handle not found
  if ( ! after_item ) {
    return false;
  }
  // create new node
  list_item_t* node = list_item_create( data );
  // handle error
  if ( !node ) {
    return false;
  }
  // insert item after
  if ( ! list_insert_item_after( list, after_item, node ) ) {
    free( node );
    return false;
  }
  return true;
}

/**
 * @fn static bool list_remove_item_internal(list_manager_t*, list_item_t*)
 * @brief Helper to remove item internally
 * @param list
 * @param node
 * @return
 */
static bool list_remove_item_internal( list_manager_t* list, list_item_t* node ) {
  // validate parameter
  if ( ! list || ! node || ! list->first ) {
    return false;
  }
  // check for detached node or head of another list
  if ( node != list->first && !node->previous ) {
    return false;
  }
  // check for detached node or tail of another list
  if ( node != list->last && !node->next ) {
    return false;
  }
  // either set next of previous or first to next
  if ( node->previous ) {
    node->previous->next = node->next;
  } else {
    list->first = node->next;
  }
  // either set previous of next of last to previous
  if ( node->next ) {
    node->next->previous = node->previous;
  } else {
    list->last = node->previous;
  }
  // reset previous and next
  node->previous = nullptr;
  node->next = nullptr;
  // return success
  return true;
}

/**
 * @fn bool list_remove_item(list_manager_t*, list_item_t*, bool)
 * @brief Remove list item
 * @param list
 * @param item
 * @param cleanup
 * @return true
 * @return false
 */
bool list_remove_item( list_manager_t* list, list_item_t* item, const bool cleanup ) {
  // remove node
  const bool result = list_remove_item_internal( list, item );
  if ( ! result ) {
    return result;
  }
  // free list item
  if ( cleanup ) {
    list->cleanup( item );
  }
  return true;
}

/**
 * @fn bool list_remove_data(list_manager_t*, uint64_t, bool)
 * @brief Remove list item
 * @param list
 * @param data
 * @param cleanup
 * @return true
 * @return false
 */
bool list_remove_data( list_manager_t* list, const uint64_t data, const bool cleanup ) {
  // handle invalid parameter
  if ( ! list || LIST_INVALID_DATA == data ) {
    return false;
  }
  // stop if not existing
  list_item_t* item = list_lookup_data( list, data );
  if ( ! item ) {
    return false;
  }
  // remove item
  return list_remove_item( list, item, cleanup );
}

/**
 * @fn bool list_insert_data(list_manager_t*, uint64_t)
 * @brief Insert data with insert callback
 * @param list
 * @param data
 * @return
 */
bool list_insert_data( list_manager_t* list, const uint64_t data ) {
  if ( ! list || LIST_INVALID_DATA == data ) {
    return false;
  }
  return list->insert( list, data );
}

/**
 * @fn list_item_t* list_insert_data_before(list_manager_t*, list_item_t*, uint64_t)
 * @brief Insert data before item
 * @param list
 * @param item
 * @param data
 * @return
 */
list_item_t* list_insert_data_before(
  list_manager_t* list,
  list_item_t* item,
  const uint64_t data
) {
  // validate parameter
  if ( ! list || ! item || LIST_INVALID_DATA == data ) {
    return nullptr;
  }
  // handle item is first one
  if ( list->first == item ) {
    return list_push_front_data( list, data );
  }
  // create new node
  list_item_t* to_insert = list_item_create( data );
  // handle error
  if ( ! to_insert ) {
    return nullptr;
  }
  // insert item
  if ( ! list_insert_item_before( list, item, to_insert ) ) {
    free( to_insert );
    return nullptr;
  }
  return to_insert;
}

/**
 * @fn list_item_t* list_insert_item_before(list_manager_t*, list_item_t*, list_item_t*)
 * @brief Wrapper to insert list item before specific item
 * @param list list to work on
 * @param item item where to insert before
 * @param to_insert item to insert
 * @return
 */
list_item_t* list_insert_item_before(
  list_manager_t* list,
  list_item_t* item,
  list_item_t* to_insert
) {
  // handle invalid parameter, empty list or item equals to insert
  if ( ! list || ! list->first || ! item || ! to_insert || item == to_insert ) {
    return nullptr;
  }
  // reject if to_insert appears to already be linked in a list
  if ( to_insert->previous || to_insert->next || to_insert == list->first ) {
    return nullptr;
  }
  // basic O(1) sanity check that `item` isn't a detached node
  if (
    ( item != list->first && !item->previous )
    || ( item != list->last  && !item->next )
  ) {
    return nullptr;
  }
  // cache previous
  list_item_t* const previous = item->previous;
  // set previous and next of to insert
  to_insert->previous = previous;
  to_insert->next = item;
  // set previous of item to to_insert
  item->previous = to_insert;
  // handle previous existing
  if ( previous ) {
    previous->next = to_insert;
  } else {
    // since item had no previous and passed the sanity check, item == list->first
    list->first = to_insert;
  }
  // return inserted item
  return to_insert;
}

/**
 * @fn list_item_t* list_insert_item_after(list_manager_t*, list_item_t*, list_item_t*)
 * @brief Wrapper to insert list item after specific item
 * @param list list to work on
 * @param item item where to insert after
 * @param to_insert item to insert
 * @return
 */
list_item_t* list_insert_item_after(
  list_manager_t* list,
  list_item_t* item,
  list_item_t* to_insert
) {
  // handle invalid parameter, empty list or item equals to insert item
  if ( ! list || ! list->first || ! item || ! to_insert || item == to_insert ) {
    return nullptr;
  }
  // reject if to_insert appears to already be linked in a list
  if ( to_insert->previous || to_insert->next || to_insert == list->first ) {
    return nullptr;
  }
  // basic O(1) sanity check that `item` isn't a detached node
  if (
    ( item != list->first && ! item->previous )
    || ( item != list->last  && ! item->next )
  ) {
    return nullptr;
  }
  // cache next
  list_item_t* const next = item->next;
  // set previous and next of to insert
  to_insert->previous = item;
  to_insert->next = next;
  // set next of item
  item->next = to_insert;
  // handle next by setting previous
  if ( next ) {
    next->previous = to_insert;
  } else {
    // since item had no next and passed the sanity check, item == list->last
    list->last = to_insert;
  }
  // return item
  return to_insert;
}

/**
 * @fn size_t list_count_item(list_manager_t*)
 * @brief Method to count list items
 * @param list
 * @return
 */
size_t list_count_item( const list_manager_t* list ) {
  size_t count = 0;
  // count all items
  for ( const list_item_t* current = list->first; current; current = current->next ) {
    count++;
  }
  // return amount
  return count;
}

/**
 * @fn list_item_t list_get_item_at_pos*(list_manager_t*, size_t)
 * @brief Helper to get item at position
 * @param list
 * @param position
 * @return
 */
list_item_t* list_get_item_at_pos( const list_manager_t* list, const size_t position ) {
  size_t to_index = 0;
  list_item_t* current = list->first;
  // get parameter item
  while ( current && to_index < position ) {
    current = current->next;
    to_index++;
  }
  // handle mismatch / overflow
  if ( to_index != position ) {
    return nullptr;
  }
  // return item
  return current;
}
