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

#ifndef _DWHCI_H
#define _DWHCI_H

#include "../../../../libusb.h"
#include "../../../../libusbd.h"
#include "response.h"

//#define DWHCI_ENABLE_DEBUG 1
#define DWHCI_ENABLE_ERROR 1

typedef enum {
  DWHCI_MICRO_FRAME_DELAY_RETRY_INVALID = 0U,
  DWHCI_MICRO_FRAME_DELAY_INTERRUPT_SSPLIT_CSPLIT = 2U,
  DWHCI_MICRO_FRAME_DELAY_INTERRUPT_RETRY_SPLIT = 1U,
  DWHCI_MICRO_FRAME_DELAY_RETRY_SPLIT = 4U,
} dwhci_micro_frame_delay_t;

#define DWHCI_CSPLIT_MAX_RETRY 4U

typedef enum {
  DWHCI_CHANNEL_STATE_DATA0 = 0,
  DWHCI_CHANNEL_STATE_DATA1 = 2,
  DWHCI_CHANNEL_STATE_DATA2 = 1,
  DWHCI_CHANNEL_STATE_MDATA = 3,
  DWHCI_CHANNEL_STATE_SETUP = 3,
} dwhci_channel_state_t;

typedef enum {
  DWHCI_SPLIT_PHASE_NONE = 0,
  DWHCI_SPLIT_PHASE_SSPLIT,
  DWHCI_SPLIT_PHASE_CSPLIT,
} dwhci_split_phase_t;

typedef enum {
  DWHCI_QUEUE_SETUP = 0,

  DWHCI_QUEUE_CHANNEL_STATUS_PENDING,
  DWHCI_QUEUE_CHANNEL_STATUS_SETUP,
  DWHCI_QUEUE_CHANNEL_STATUS_DATA,
  DWHCI_QUEUE_CHANNEL_STATUS_DATA_CANCEL_RETRY,
  DWHCI_QUEUE_CHANNEL_STATUS_ACK,
  DWHCI_QUEUE_CHANNEL_STATUS_ACK_CANCEL_RETRY,
  DWHCI_QUEUE_CHANNEL_STATUS_DONE,

  DWHCI_QUEUE_POLL_STATUS_PENDING,
  DWHCI_QUEUE_POLL_STATUS_DATA,
  DWHCI_QUEUE_POLL_STATUS_ACK ,
  DWHCI_QUEUE_POLL_STATUS_DONE,
  DWHCI_QUEUE_POLL_STATUS_WAIT,
  DWHCI_QUEUE_POLL_STATUS_CANCEL,

  DWHCI_QUEUE_CANCEL,
  DWHCI_QUEUE_CANCEL_DONE,
} dwhci_queue_status_t;

/**
 * @brief Channel queue entry
 */
typedef struct channel_queue_entry {
  /** queue entry data */
  void* data;
  /** data size */
  size_t data_size;
  /** channel that was used by queue entry */
  uint8_t channel;
  /** queue status */
  dwhci_queue_status_t status;
  /** queue status */
  dwhci_queue_status_t previous_status;
  /** split phase */
  dwhci_split_phase_t split_phase;
  /** data buffer */
  void* buffer;
  /** transfer buffer size */
  uint32_t buffer_size_to_transfer;
  /** transfer max packet size */
  uint32_t packet_size;
  /** buffer offset for transfer */
  uint32_t buffer_offset;
  /** transferred data */
  uint32_t transferred;
  /** response info */
  uint64_t response_info;
  /** origin */
  pid_t origin;
  /** channel prepared flag */
  bool prepared;
  /** interval */
  uint32_t interval;
  /** message */
  void* message;
  /** message size */
  size_t message_size;
  /** registered timer */
  uint64_t timer;
  /** error */
  libusb_transfer_error_t error;
  /** transfer status */
  libusb_transfer_error_t transfer_status;
  /** previous transfer status */
  libusb_transfer_error_t previous_transfer_status;
  /** poll channel state */
  dwhci_channel_state_t poll_state;
  /** last tick count */
  uint64_t last_tick_count;
  /** poll timer */
  uint64_t poll_timer_id;
  /** channel data state */
  dwhci_channel_state_t channel_data_state;
  /** polling timeout */
  uint64_t poll_timeout;
  /** setup timeout */
  uint64_t setup_timeout;
  /** timer frequency */
  uint64_t timer_frequency;
  /** flag indicating to continue after interrupt */
  bool continue_after_interrupt;
  /** struct for dwhci related variables */
  struct
  {
    /** ssplit frame number */
    uint32_t start_frame_num;
    /** first csplit */
    uint32_t first_csplit;
    /** previous csplit frame number */
    uint32_t previous_current_frame_num;
    /** csplit frame number */
    uint32_t current_frame_num;
    /** csplit count */
    uint32_t csplit_count;
    /** initial dwhci characteristic, used when restarting split transaction */
    uint32_t characteristic;
    /** initial dwhci split control, used when restarting split transaction */
    uint32_t split_control;
    /** initial dwhci transfer data, used when restarting split transaction */
    uint32_t transfer_data;
    /** initial dwhci dma address, used when restarting split transaction */
    uint32_t dma_address;
    /** retry current state in n micro frames */
    dwhci_micro_frame_delay_t retry_in_micro_frames;
  } dwhci;
  /** pointer to next entry */
  struct channel_queue_entry* next;
  /** pointer to previous entry */
  struct channel_queue_entry* prev;
} channel_queue_entry_t;

/**
 * @brief start of frame slot representation
 */
typedef struct {
  /** pending flag */
  bool pending;
  /** arm uframe */
  uint16_t arm_uframe;
  /** target uframe */
  uint16_t target_uframe;
  /** characteristic to write */
  uint32_t characteristic;
  /** split control */
  uint32_t split_control;
  /** queue entry */
  channel_queue_entry_t* entry;
} start_of_frame_slot_t;

/**
 * @brief port speed enum
 */
typedef enum {
  PORT_SPEED_HIGH = 0,
  PORT_SPEED_FULL = 1,
  PORT_SPEED_LOW = 2,
} port_speed_t;

/**
 * @brief Configuration object
 */
typedef struct {
  /**
   * @brief Channel object
   */
  struct {
    /** channel count */
    uint32_t count;
    /** allocated channels */
    uint32_t allocated;
  } channel;
  /** queue entry list */
  channel_queue_entry_t* list;
  /** start of frame slots */
  start_of_frame_slot_t* sof;
  /** port speed */
  port_speed_t host_port_speed;
} dwhci_configuration_t;

extern int fd_iomem;
extern void* databuffer;
extern dwhci_configuration_t configuration;

void dwhci_schedule_at_start_of_frame( uint16_t, uint16_t, uint32_t, uint32_t, channel_queue_entry_t* );
response_t dwhci_prepare_channel( uint32_t, uint32_t, uint8_t, uint32_t, dwhci_channel_state_t, const libusb_pipe_address_t*, bool, channel_queue_entry_t* );
response_t dwhci_allocate_channel( uint8_t* );
response_t dwhci_free_channel( uint8_t );
response_t dwhci_queue_add_entry( const void*, size_t, dwhci_queue_status_t, channel_queue_entry_t** );
void dwhci_queue_queue_entry( channel_queue_entry_t* );
response_t dwhci_queue_remove_entry( channel_queue_entry_t*, bool );
response_t dwhci_queue_get_active_by_channel( uint8_t, channel_queue_entry_t** );
response_t dwhci_enable_channel_interrupt( uint8_t );
response_t dwhci_disable_channel_interrupt( uint8_t );
response_t dwhci_channel_prepare_dma( channel_queue_entry_t* );
response_t dwhci_channel_send_async_start_channel( channel_queue_entry_t* );
response_t dwhci_channel_send_async_stop_channel( channel_queue_entry_t*, bool );
response_t dwhci_channel_send_async_setup( channel_queue_entry_t* );
response_t dwhci_channel_send_async_data( channel_queue_entry_t* );
response_t dwhci_channel_send_async_ack( channel_queue_entry_t* );
response_t dwhci_channel_send_async_done( channel_queue_entry_t* );
response_t dwhci_channel_send_cancel( channel_queue_entry_t* );
response_t dwhci_channel_send_cancel_done( channel_queue_entry_t* );
response_t dwhci_channel_async_continue( channel_queue_entry_t* );
response_t dwhci_channel_send_async( const usb_control_message_t*, size_t, const usbd_control_message_t*, uint64_t );
response_t dwhci_channel_poll_async_data( channel_queue_entry_t* );
response_t dwhci_channel_poll_async_ack( channel_queue_entry_t* );
response_t dwhci_channel_poll_async_done( channel_queue_entry_t* );
response_t dwhci_channel_poll_async( const usb_interrupt_poll_t*, size_t, const usbd_interrupt_message_t*, pid_t );
response_t dwhci_get_next_entry( channel_queue_entry_t** );
response_t dwhci_continue_next( channel_queue_entry_t* );
response_t dwhci_next_usb_pid( dwhci_channel_state_t, uint32_t, uint8_t* );
response_t dwhci_cancel_by_device( uint32_t );
response_t dwhci_power_on( void );
response_t dwhci_core_flush_tx_fifo( uint32_t );
response_t dwhci_core_flush_rx_fifo( void );
void dwhci_enable_start_of_frame_interrupt( void );
void dwhci_disable_start_of_frame_interrupt( void );
response_t dwhci_init( void );

#endif
