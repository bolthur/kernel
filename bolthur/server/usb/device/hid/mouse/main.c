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

#include <stdio.h>
#include <sys/bolthur.h>
#include "rpc.h"
#include "handler.h"
#include "mouse.h"
#include "../../../../libusbd.h"
#include "../../../../../library/usb/usb.h"
#include "../../../../../library/hid/hid.h"
#include "../../../../../library/vfs/dev.h"
#include "../../../../../library/vfs/handler.h"

/**
 * @fn int main(int, char*[])
 * @brief main entry point
 *
 * @param argc
 * @param argv
 * @return
 */
int main( [[maybe_unused]] int argc, [[maybe_unused]] char* argv[] ) {
  // register rpc
  #if defined( MOUSE_ENABLE_OUTPUT )
    STARTUP_PRINT( "Setup rpc handler\r\n" )
  #endif
  if ( !rpc_init() ) {
    #if defined( MOUSE_ENABLE_OUTPUT )
      STARTUP_PRINT( "Unable to bind rpc handler\r\n" )
    #endif
    return -1;
  }

  // initialize handler logic
  #if defined( MOUSE_ENABLE_OUTPUT )
    STARTUP_PRINT( "Setup handler logic\r\n" )
  #endif
  int result = handler_init();
  if ( 0 != result ) {
    #if defined( MOUSE_ENABLE_OUTPUT )
      STARTUP_PRINT( "Unable to initialize handler logic: %s\r\n", strerror( result ) )
    #endif
    return -1;
  }

  // initialize usb library
  #if defined( MOUSE_ENABLE_OUTPUT )
    STARTUP_PRINT( "Setup usb library\r\n" )
  #endif
  result = usb_init();
  if ( 0 != result ) {
    #if defined( MOUSE_ENABLE_OUTPUT )
      STARTUP_PRINT( "Unable to initialize usb library: %s\r\n", strerror( result ) )
    #endif
    return -1;
  }

  // initialize hid library
  #if defined( MOUSE_ENABLE_OUTPUT )
    STARTUP_PRINT( "Setup hid library\r\n" )
  #endif
  result = hid_init();
  if ( 0 != result ) {
    #if defined( MOUSE_ENABLE_OUTPUT )
      STARTUP_PRINT( "Unable to initialize hid library: %s\r\n", strerror( result ) )
    #endif
    return -1;
  }

  // query allowed rpc origin
  pid_t allowed_rpc_origin = vfs_get_file_handler( HID_DEVICE_PATH );
  if ( -1 == allowed_rpc_origin ) {
    #if defined( MOUSE_ENABLE_OUTPUT )
      STARTUP_PRINT( "Unable to get handler id of %s\r\n", HID_DEVICE_PATH )
    #endif
    return -1;
  }
  // push to valid origin
  if ( ! bolthur_rpc_origin_push_valid( allowed_rpc_origin ) ) {
    #if defined( MOUSE_ENABLE_OUTPUT )
      STARTUP_PRINT( "Unable to push mount pid to valid origin list!\r\n" )
    #endif
    return -1;
  }
  // query allowed rpc origin
  allowed_rpc_origin = vfs_get_file_handler( USBD_DEVICE_PATH );
  if ( -1 == allowed_rpc_origin ) {
    #if defined( MOUSE_ENABLE_OUTPUT )
      STARTUP_PRINT( "Unable to get handler id of %s\r\n", USBD_DEVICE_PATH )
    #endif
    return -1;
  }
  // push to valid origin
  if ( ! bolthur_rpc_origin_push_valid( allowed_rpc_origin ) ) {
    #if defined( MOUSE_ENABLE_OUTPUT )
      STARTUP_PRINT( "Unable to push mount pid to valid origin list!\r\n" )
    #endif
    return -1;
  }

  // registering handler
  #if defined( MOUSE_ENABLE_OUTPUT )
    STARTUP_PRINT( "Registering handler at hid\r\n" )
  #endif
  result = hid_register_handler( LIBUSB_HID_USAGE_PAGE_DESKTOP_MOUSE );
  if ( 0 != result ) {
    #if defined( MOUSE_ENABLE_OUTPUT )
      STARTUP_PRINT( "Unable to register handler at hid\r\n" )
    #endif
    return -1;
  }

  // enable rpc
  #if defined( MOUSE_ENABLE_OUTPUT )
    STARTUP_PRINT( "Enable rpc\r\n" )
  #endif
  _syscall_rpc_set_ready( true );

  // set nice level
  #if defined( MOUSE_ENABLE_OUTPUT )
    STARTUP_PRINT( "Set nice level\r\n" )
  #endif
  if ( 0 != nice( -15 ) ) {
    #if defined( MOUSE_ENABLE_OUTPUT )
      STARTUP_PRINT( "Unable to set nice level\r\n" )
    #endif
    return -1;
  }

  // add device file
  #if defined( MOUSE_ENABLE_OUTPUT )
    STARTUP_PRINT( "Sending device to vfs\r\n" )
  #endif
  constexpr uint32_t device_info[] = {
    // generic
    GENERIC_ATTACH,
    GENERIC_DETACH,
    GENERIC_POLL_INTERRUPT,
    // specific
    MOUSE_REGISTER_HANDLER,
    MOUSE_UNREGISTER_HANDLER,
  };
  if ( ! vfs_dev_add_file( MOUSE_DEVICE_PATH, device_info, 5, nullptr ) ) {
    #if defined( MOUSE_ENABLE_OUTPUT )
      STARTUP_PRINT( "Unable to add dev usbd\r\n" )
    #endif
    return -1;
  }

  // wait for rpc
  bolthur_rpc_wait_block();
  return 0;
}
