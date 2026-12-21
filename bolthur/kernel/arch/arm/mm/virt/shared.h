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

#ifndef _ARCH_ARM_MM_VIRT_SHARED_H
#define _ARCH_ARM_MM_VIRT_SHARED_H

#if defined( ELF32 )
  /** @brief Temporary space start */
  #define TEMPORARY_SPACE_START 0xF1000000
  /** @brief Temporary space size */
  #define TEMPORARY_SPACE_SIZE 0xFFFFFF
#elif defined( ELF64 )
  #error "ELF64 not yet supported"
#endif

#endif
