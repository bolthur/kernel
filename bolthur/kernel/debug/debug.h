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

#ifndef _DEBUG_DEBUG_H
#define _DEBUG_DEBUG_H

#include "../lib/stdio.h"

/**
 * @brief Debug output define
 */
#define DEBUG_OUTPUT( ... ) \
  do { \
    const char* f = ( const char* )__func__; \
    if ( f ) { \
      printf( "[ %s:%4d ] ", f, __LINE__ ); \
      printf( __VA_ARGS__ ); \
    } \
  } while ( false );

#endif
