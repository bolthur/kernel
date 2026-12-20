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

#include <inttypes.h>
#include <sys/errno.h>
#include <sys/mman.h>
#include "../../timer.h"
#include "../../mmio.h"
#include "../../rpc.h"
#include "../../constants.h"
#include "../../dwhci.h"
#include "../../../../libhcd.h"
#include "../../../../../../../library/usb/usb.h"
#include "../../../../../../../library/util/max.h"

/**
 * @fn void toggle_split_phase(const uint32_t, channel_queue_entry_t*);
 * @brief Wrapper to toggle between split phases
 * @param channel_interrupt
 * @param entry
 */
static bool toggle_split_phase( const uint32_t channel_interrupt, channel_queue_entry_t* entry ) {
  if ( DWHCI_SPLIT_PHASE_NONE == entry->split_phase ) {
    return true;
  }
  if ( DWHCI_SPLIT_PHASE_SSPLIT == entry->split_phase ) {
    if (
      channel_interrupt & HCD_CHANNEL_INTERRUPT_NEGATIVE_ACKNOWLEDGEMENT
      && DWHCI_QUEUE_POLL_STATUS_DATA != entry->status
    ) {
      return false;
    }
    if ( channel_interrupt & HCD_CHANNEL_INTERRUPT_NOT_YET ) {
      return false;
    }
    entry->split_phase = DWHCI_SPLIT_PHASE_CSPLIT;
    return false;
  } else if ( DWHCI_SPLIT_PHASE_CSPLIT == entry->split_phase ) {
    if ( channel_interrupt & HCD_CHANNEL_INTERRUPT_NOT_YET ) {
      return false;
    }
    if (
      channel_interrupt & HCD_CHANNEL_INTERRUPT_NEGATIVE_ACKNOWLEDGEMENT
      && DWHCI_QUEUE_POLL_STATUS_DATA != entry->status
    ) {
      return false;
    }
    if (
      channel_interrupt & HCD_CHANNEL_INTERRUPT_NEGATIVE_ACKNOWLEDGEMENT
      && DWHCI_QUEUE_POLL_STATUS_DATA == entry->status
    ) {
      entry->split_phase = DWHCI_SPLIT_PHASE_SSPLIT;
      return true;
    }
    if (channel_interrupt & HCD_CHANNEL_INTERRUPT_TRANSFER_COMPLETE) {
      // CSPLIT completed the current USB transaction.
      entry->split_phase = DWHCI_SPLIT_PHASE_SSPLIT;
      return true;
    }

  }
  return false;
}

/**
 * @fn bool has_pending_start_of_frame_tasks(void)
 * @brief Helper to check whether there are pending sof tasks
 * @return
 */
static bool has_pending_start_of_frame_tasks( void ) {
  for ( uint32_t channel = 0; channel < configuration.channel.count; channel++ ) {
    // return true if pending
    if ( configuration.sof[ channel ].pending ) {
      return true;
    }
  }
  // nothing more pending
  return false;
}

/**
 * @fn int16_t uframe_diff(const uint16_t, const uint16_t)
 * @brief Helper to calculate uframe diff
 * @param a
 * @param b
 * @return
 */
static inline int16_t uframe_diff( const uint16_t a, const uint16_t b ) {
  int16_t diff = ( int16_t )( ( a - b ) & 0x3FFF );
  if ( diff & 0x2000 ) {
    diff |= ( int16_t )0xC000;
  }
  return diff;
}

/**
 * @fn void process_start_of_frame_schedule(void)
 * @brief Process start of frame scheduled entries
 */
static void process_start_of_frame_schedule( void ) {
  // read frame
  const uint16_t now = mmio_read( PERIPHERAL_DWHCI_HOST_FRM_NUM ) & 0x3FFF;
  // iterate over channels
  for ( uint32_t channel = 0; channel < configuration.channel.count; channel++ ) {
    // get slot
    start_of_frame_slot_t* slot = &configuration.sof[ channel ];
    // skip if not pending
    if ( ! slot->pending ) {
      continue;
    }
    // get delta time
    const int16_t delta = uframe_diff( now, slot->arm_uframe );
    // handle target frame not yet reached
    if ( 0 > delta ) {
      continue;
    }
    // handle case of delayed start
    if ( ! slot->entry->dwhci.start_frame_num ) {
      #if defined(  DWHCI_ENABLE_DEBUG )
        EARLY_STARTUP_PRINT( "Starting regularly\r\n" )
      #endif
      // calculate target frame
      const uint16_t actual_target = ( ( now + 1 ) & 0x3FFF );
      // set start frame number
      slot->entry->dwhci.start_frame_num = now + 1;
      // just enable channel without odd frame
      slot->characteristic |= HCD_DWHCI_CHAN_CHARACTER_ODD_FRAME( actual_target & 1 )
        | HCD_DWHCI_CHAN_CHARACTER_ENABLE( 1 );
      // for data polling reset last tick count
      if ( DWHCI_QUEUE_POLL_STATUS_DATA == slot->entry->status ) {
        slot->entry->last_tick_count = _syscall_timer_tick_count();
      }
      // reset timers
      if ( slot->entry->timer ) {
        _syscall_timer_release( slot->entry->timer );
        slot->entry->timer = 0;
      }
      // setup timer again
      if ( slot->entry->setup_timeout || slot->entry->interval ) {
        slot->entry->timer = timer_acquire(
          slot->entry->setup_timeout
            ? slot->entry->setup_timeout
            : uint32_max( slot->entry->interval * 3, 50 )
        );
        const int e = errno;
        if ( e && e != ETIME ) {
          #if defined(  DWHCI_ENABLE_ERROR )
            EARLY_STARTUP_PRINT( "Error while acquiring timer: %s\r\n", strerror( e ) )
          #endif
        }
      }
    // handle case of ssplit->csplit or csplit retry
    } else {
      #if defined(  DWHCI_ENABLE_DEBUG )
        EARLY_STARTUP_PRINT( "ssplit->csplit or csplit retry\r\n" )
      #endif
      // calculate actual target
      // default case delta equal to 0: we reached exact uframe we wanted
      // special case delta > 0: one sof was missed, so schedule for next
      const uint16_t actual_target = ! delta ? slot->target_uframe : ( ( now + 1 ) & 0x3FFF );
      // write registers
      mmio_write( PERIPHERAL_DWHCI_HOST_CHAN_SPLIT_CTRL( channel ), slot->split_control );
      // prepare characteristic
      slot->characteristic |= HCD_DWHCI_CHAN_CHARACTER_ODD_FRAME( actual_target & 1 )
        | HCD_DWHCI_CHAN_CHARACTER_ENABLE( 1 );
      // save first csplit
      if ( ! slot->entry->dwhci.first_csplit ) {
        slot->entry->dwhci.first_csplit = actual_target;
      }
    }
    // write back characteristic
    mmio_write( PERIPHERAL_DWHCI_HOST_CHAN_CHARACTER( channel ), slot->characteristic );
    // set pending to false
    slot->pending = false;
  }
}

/**
 * @fn void rpc_interrupt_handle(size_t, pid_t, uint64_t, uint64_t)
 * @brief Interrupt handler
 * @param type message type
 * @param origin origin of the message
 * @param data_info data id
 * @param response_info response info
 */
void rpc_interrupt_handle(
  [[maybe_unused]] size_t type,
  [[maybe_unused]] pid_t origin,
  [[maybe_unused]] uint64_t data_info,
  [[maybe_unused]] uint64_t response_info
) {
  #if defined( DWHCI_ENABLE_DEBUG )
    EARLY_STARTUP_PRINT( "Interrupt handler called\r\n" )
  #endif
  [[maybe_unused]] uint32_t frame_num_entry = mmio_read(
    PERIPHERAL_DWHCI_HOST_FRM_NUM );
  // read interrupt register
  const uint32_t interrupt = mmio_read( PERIPHERAL_DWHCI_CORE_INT_STAT )
    & mmio_read( PERIPHERAL_DWHCI_CORE_INT_MASK );
  #if defined( DWHCI_ENABLE_DEBUG )
    EARLY_STARTUP_PRINT( "interrupt = %#"PRIx32"\r\n", interrupt )
  #endif
  // handle start of frame
  if ( interrupt & HCD_DWHCI_CORE_INT_MASK_SOF_INTR ) {
    #if defined( DWHCI_ENABLE_DEBUG )
      EARLY_STARTUP_PRINT( "SOF-HANDLING\r\n" )
    #endif
    // process scheduled stuff
    process_start_of_frame_schedule();
    // check for pending start of frame tasks
    if ( ! has_pending_start_of_frame_tasks() ) {
      // deactivate sof interrupt
      dwhci_disable_start_of_frame_interrupt();
    }
  }
  // clear host channel interrupt
  uint32_t channel_interrupt = 0;
  // 32 channels is much more than needed, since rpi only has 8 channels
  uint32_t hcint[ 32 ] = { 0 };
  // handle interrupt itself
  if ( interrupt & HCD_DWHCI_CORE_INT_MASK_HC_INTR ) {
    // get channel interrupt
    channel_interrupt = mmio_read( PERIPHERAL_DWHCI_HOST_ALLCHAN_INT ) &
      mmio_read( PERIPHERAL_DWHCI_HOST_ALLCHAN_INT_MASK );
    // iterate channels, save hcint and mark as handled
    for ( uint32_t channel = 0; channel < configuration.channel.count; channel++ ) {
      // handle channel interrupt
      if ( channel_interrupt & ( 1U << channel ) ) {
        // cache status
        hcint[ channel ] = mmio_read( PERIPHERAL_DWHCI_HOST_CHAN_INT( channel ) );
        // write back to clear
        mmio_write( PERIPHERAL_DWHCI_HOST_CHAN_INT( channel ), hcint[ channel ] );
      }
    }
  }
  #if defined( DWHCI_ENABLE_DEBUG )
    EARLY_STARTUP_PRINT( "interrupt %"PRIx32": channel_interrupt: %"PRIx32"\r\n",
      interrupt, channel_interrupt )
  #endif
  // clear interrupt
  mmio_write( PERIPHERAL_DWHCI_CORE_INT_STAT, interrupt );
  // handle interrupt itself
  if ( interrupt & HCD_DWHCI_CORE_INT_MASK_HC_INTR ) {
    // debug output
    #if defined( DWHCI_ENABLE_DEBUG )
      EARLY_STARTUP_PRINT( "Handling now channel interrupts\r\n" )
    #endif
    // iterate over channels
    for ( uint32_t channel = 0; channel < configuration.channel.count; channel++ ) {
      // handle no channel interrupt
      if ( ! ( channel_interrupt & ( 1U << channel ) ) ) {
        continue;
      }
      #if defined( DWHCI_ENABLE_DEBUG )
        EARLY_STARTUP_PRINT( "channel = %"PRIu32"\r\n", channel )
      #endif
      // get queue entry matching to channel
      channel_queue_entry_t* entry;
      const response_t result = dwhci_queue_get_active_by_channel( ( uint8_t )channel, &entry );
      if ( HCD_RESPONSE_OK != result ) {
        // debug output
        #if defined( DWHCI_ENABLE_DEBUG )
          EARLY_STARTUP_PRINT( "No queued entry found for channel %"PRIu32"\r\n", channel )
        #endif
        // skip rest
        continue;
      }
      // get channel interrupt from previously cached array
      const uint32_t cipt = hcint[ channel ];

      bool error = false;
      #if defined( DWHCI_ENABLE_DEBUG )
        [[maybe_unused]] libusb_transfer_error_t previous = entry->previous_transfer_status;
      #endif

      #if defined( DWHCI_ENABLE_DEBUG )
        EARLY_STARTUP_PRINT( "cipt = %#"PRIx32"\r\n", cipt )
        EARLY_STARTUP_PRINT( "status = %d\r\n", entry->status )
      #endif
      if ( cipt & HCD_CHANNEL_INTERRUPT_TRANSFER_COMPLETE ) {
        #if defined( DWHCI_ENABLE_DEBUG )
          EARLY_STARTUP_PRINT( "Transfer complete for channel %"PRIu32"\r\n", channel )
        #endif
        entry->transfer_status |= LIBUSB_TRANSFER_ERROR_COMPLETE;
      }
      if ( cipt & HCD_CHANNEL_INTERRUPT_HALT ) {
        #if defined( DWHCI_ENABLE_DEBUG )
          EARLY_STARTUP_PRINT( "Halt for channel %"PRIu32"\r\n", channel )
        #endif
        entry->transfer_status |= LIBUSB_TRANSFER_ERROR_HALT;
      }
      if ( cipt & HCD_CHANNEL_INTERRUPT_AHB_ERROR ) {
        #if defined( DWHCI_ENABLE_DEBUG )
          EARLY_STARTUP_PRINT( "AHB Error for channel %"PRIu32"\r\n", channel )
        #endif
        entry->error |= LIBUSB_TRANSFER_ERROR_AHB_ERROR;
        error = true;
      }
      if ( cipt & HCD_CHANNEL_INTERRUPT_STALL ) {
        #if defined( DWHCI_ENABLE_DEBUG )
          EARLY_STARTUP_PRINT( "Stall for channel %"PRIu32"\r\n", channel )
        #endif
        entry->error |= LIBUSB_TRANSFER_ERROR_STALL;
        error = true;
      }
      if ( cipt & HCD_CHANNEL_INTERRUPT_NEGATIVE_ACKNOWLEDGEMENT ) {
        #if defined( DWHCI_ENABLE_DEBUG )
          EARLY_STARTUP_PRINT( "Nack for channel %"PRIu32"\r\n", channel )
        #endif
        entry->error |= LIBUSB_TRANSFER_ERROR_NO_ACKNOWLEDGE;
      }
      if ( cipt & HCD_CHANNEL_INTERRUPT_ACKNOWLEDGEMENT ) {
        #if defined( DWHCI_ENABLE_DEBUG )
          EARLY_STARTUP_PRINT( "Ack for channel %"PRIu32"\r\n", channel )
        #endif
      }
      if ( cipt & HCD_CHANNEL_INTERRUPT_NOT_YET ) {
        #if defined( DWHCI_ENABLE_DEBUG )
          EARLY_STARTUP_PRINT( "Not yet for channel %"PRIu32"\r\n", channel )
        #endif
        entry->error |= LIBUSB_TRANSFER_ERROR_NOT_YET_ERROR;
      }
      if ( cipt & HCD_CHANNEL_INTERRUPT_TRANSACTION_ERROR ) {
        #if defined( DWHCI_ENABLE_DEBUG )
          EARLY_STARTUP_PRINT( "Transaction error for channel %"PRIu32"\r\n", channel )
        #endif
        entry->error |= LIBUSB_TRANSFER_ERROR_TRANSACTION;
        error = true;
      }
      if ( cipt & HCD_CHANNEL_INTERRUPT_BABBLE_ERROR ) {
        #if defined( DWHCI_ENABLE_DEBUG )
          EARLY_STARTUP_PRINT( "Babble error for channel %"PRIu32"\r\n", channel )
        #endif
        entry->error |= LIBUSB_TRANSFER_ERROR_BABBLE;
        error = true;
      }
      if ( cipt & HCD_CHANNEL_INTERRUPT_FRAME_OVERRUN ) {
        #if defined( DWHCI_ENABLE_DEBUG )
          EARLY_STARTUP_PRINT( "Frame overrun for channel %"PRIu32"\r\n", channel )
        #endif
        entry->error |= LIBUSB_TRANSFER_ERROR_FRAME_OVERRUN;
        error = true;
      }
      if ( cipt & HCD_CHANNEL_INTERRUPT_DATA_TOGGLE_ERROR ) {
        #if defined( DWHCI_ENABLE_DEBUG )
          EARLY_STARTUP_PRINT( "Data toggle error for channel %"PRIu32"\r\n", channel )
        #endif
        entry->error |= LIBUSB_TRANSFER_ERROR_DATA_TOGGLE;
        error = true;
      }
      if ( cipt & HCD_CHANNEL_INTERRUPT_BUFFER_NOT_AVAILABLE ) {
        #if defined( DWHCI_ENABLE_DEBUG )
          EARLY_STARTUP_PRINT( "Buffer not available for channel %"PRIu32"\r\n", channel )
        #endif
        entry->error |= LIBUSB_TRANSFER_ERROR_BUFFER_NOT_AVAILABLE;
        error = true;
      }
      if ( cipt & HCD_CHANNEL_INTERRUPT_EXCESSIVE_TRANSMISSION ) {
        #if defined( DWHCI_ENABLE_DEBUG )
          EARLY_STARTUP_PRINT( "Excessive transmission for channel %"PRIu32"\r\n", channel )
        #endif
        entry->error |= LIBUSB_TRANSFER_ERROR_BUFFER_EXCESSIVE_TRANSMISSION;
        error = true;
      }
      if ( cipt & HCD_CHANNEL_INTERRUPT_FRAME_LIST_ROLLOVER ) {
        #if defined( DWHCI_ENABLE_DEBUG )
          EARLY_STARTUP_PRINT( "Rollover for channel %"PRIu32"\r\n", channel )
        #endif
        entry->error |= LIBUSB_TRANSFER_ERROR_LIST_ROLLOVER;
        error = true;
      }
      // extract transfer size
      const uint32_t transfer_size = mmio_read( PERIPHERAL_DWHCI_HOST_CHAN_XFER_SIZE( channel ) );
      // extract remaining
      const uint32_t remaining = HCD_DWHCI_CHAN_XFER_SIZE_TRANSFER_SIZE( transfer_size );
      // calculate transferred
      uint32_t transferred = entry->buffer_size_to_transfer - remaining;

      #if defined( DWHCI_ENABLE_DEBUG )
        EARLY_STARTUP_PRINT( "transfer_size = %"PRIx32"\r\n", transfer_size )
      #endif

      const uint32_t requested = entry->buffer_size_to_transfer;
      // toggle possible split phase entry
      const bool split_complete = toggle_split_phase( cipt, entry );
      // handle short transfer
      const bool short_response = transferred < requested && transferred < entry->packet_size;
      // transfer complete flag
      const bool transfer_complete = cipt & HCD_CHANNEL_INTERRUPT_TRANSFER_COMPLETE;
      const bool channel_halted = cipt & HCD_CHANNEL_INTERRUPT_HALT;
      const bool channel_nack = cipt & HCD_CHANNEL_INTERRUPT_NEGATIVE_ACKNOWLEDGEMENT;
      const bool channel_not_yet = cipt & HCD_CHANNEL_INTERRUPT_NOT_YET;

      // handle nack, not yet or no split complete => retry
      if (
        // treat nack as retry
        (
          channel_nack
          && DWHCI_QUEUE_POLL_STATUS_DATA != entry->status
        // treat not yet as retry
        ) || (
          channel_not_yet
          && DWHCI_QUEUE_POLL_STATUS_DATA != entry->status
        // treat split phase with no split complete as retry
        ) || (
          ! transfer_complete
          && ! split_complete
          && DWHCI_QUEUE_POLL_STATUS_DATA != entry->status
        )
      ) {
        #if defined( DWHCI_ENABLE_DEBUG )
          EARLY_STARTUP_PRINT( "cipt = %"PRIx32" / %d / %d / %d / %d\r\n",
            cipt,
            channel_nack,
            channel_not_yet,
            !transfer_complete && !split_complete,
            entry->status
          )
        #endif
        // reset error
        entry->error = 0;
        // set retry in n microframes
        if (
          DWHCI_SPLIT_PHASE_NONE != entry->split_phase
          && PORT_SPEED_HIGH == configuration.host_port_speed
        ) {
          entry->dwhci.retry_in_micro_frames = DWHCI_MICRO_FRAME_DELAY_RETRY_SPLIT;
          continue;
        }
        // write transfer size
        entry->dwhci.previous_current_frame_num = mmio_read( PERIPHERAL_DWHCI_HOST_FRM_NUM );
        // read character and enable it again
        uint32_t characteristic = mmio_read( PERIPHERAL_DWHCI_HOST_CHAN_CHARACTER( channel ) );
        characteristic &= ~HCD_DWHCI_CHAN_CHARACTER_DISABLE( 1 );
        characteristic |= HCD_DWHCI_CHAN_CHARACTER_ENABLE( 1 );
        mmio_write( PERIPHERAL_DWHCI_HOST_CHAN_CHARACTER( channel ), characteristic );
        // skip rest
        continue;
      }

      // on short response we've to reset buffer size to transfer because it marks
      // the end of usb transaction
      if ( short_response ) {
        entry->buffer_size_to_transfer = 0;
      }

      // print error if set
      #if defined( DWHCI_ENABLE_ERROR )
        if ( error ) {
          EARLY_STARTUP_PRINT( "Error while handling request: %#x\r\n", entry->error )
        }
      #endif

      // handle csplit for interrupt polling
      if (
        DWHCI_SPLIT_PHASE_CSPLIT == entry->split_phase // handle split phase csplit
        && DWHCI_QUEUE_POLL_STATUS_DATA == entry->status // ... for data polling
        && ! split_complete // ... no split complete
        && ! transfer_complete // ... no transfer complete
        && ! channel_nack // ... and no nack
        && ! error // ... and no other error
      ) {
        // calculate difference and finally passed milliseconds
        const uint64_t tick = _syscall_timer_tick_count();
        const uint64_t difference = tick - entry->last_tick_count;
        const uint64_t passed_milliseconds = ( difference * 1000ULL ) / entry->timer_frequency;
        // handle timeout not reached and csplit count for retry not yet reached
        if ( DWHCI_CSPLIT_MAX_RETRY > entry->dwhci.csplit_count && passed_milliseconds < entry->poll_timeout ) {
          // reset error
          entry->error = 0;
          // increment csplit count
          entry->dwhci.csplit_count++;
          // set retry
          entry->dwhci.retry_in_micro_frames = entry->dwhci.previous_current_frame_num
            ? DWHCI_MICRO_FRAME_DELAY_INTERRUPT_RETRY_SPLIT
            : DWHCI_MICRO_FRAME_DELAY_INTERRUPT_SSPLIT_CSPLIT;
          // skip rest
          continue;
        }
        #if defined( DWHCI_ENABLE_DEBUG )
          EARLY_STARTUP_PRINT(
            "RPC ENTRY: HFNUM = %#"PRIx32" frame=%"PRIu32" uframe=%"PRIu32"\r\n",
            frame_num_entry,
            (frame_num_entry >> 3) & 0x7FF,
            frame_num_entry & 0x7
          )
          EARLY_STARTUP_PRINT(
            "SSPLIT: HFNUM = %#"PRIx32" frame=%"PRIu32" uframe=%"PRIu32"\r\n",
            entry->dwhci.start_frame_num,
            (entry->dwhci.start_frame_num >> 3) & 0x7FF,
            entry->dwhci.start_frame_num & 0x7
          )
          EARLY_STARTUP_PRINT(
            "FIRST CSPLIT: HFNUM = %#"PRIx32" frame=%"PRIu32" uframe=%"PRIu32"\r\n",
            entry->dwhci.first_csplit,
            (entry->dwhci.first_csplit >> 3) & 0x7FF,
            entry->dwhci.first_csplit & 0x7
          )
          EARLY_STARTUP_PRINT(
            "CSPLIT: HFNUM = %#"PRIx32" frame=%"PRIu32" uframe=%"PRIu32"\r\n",
            entry->dwhci.current_frame_num,
            (entry->dwhci.current_frame_num >> 3) & 0x7FF,
            entry->dwhci.current_frame_num & 0x7
          )
          // print interrupt
          EARLY_STARTUP_PRINT( "cipt = %#"PRIx32"\r\n", cipt )
          EARLY_STARTUP_PRINT( "entry->channel = %"PRIu32"\r\n", channel )
          EARLY_STARTUP_PRINT( "Timeout reached, cancelling current poll: %"PRIu64" >= %"PRIu64" or %d <= %"PRIu32"\r\n",
            passed_milliseconds, entry->poll_timeout, DWHCI_CSPLIT_MAX_RETRY, entry->dwhci.csplit_count )
          EARLY_STARTUP_PRINT( "tick = %"PRIu64", last_tick_count = %"PRIu64"\r\n", tick, entry->last_tick_count )
        #endif
        // continue with poll cancel after loop
        entry->status = DWHCI_QUEUE_POLL_STATUS_CANCEL;
        entry->continue_after_interrupt = true;
        continue;
      }

      // debug output
      #if defined( DWHCI_ENABLE_DEBUG )
        if ( DWHCI_QUEUE_POLL_STATUS_DATA != entry->status ) {
          EARLY_STARTUP_PRINT( "cipt = %#"PRIx32"\r\n", cipt )
        }
      #endif

      // reduce packet size if something was transferred
      if (
        transferred > 0
        || ( transferred == 0 && split_complete )
      ) {
        #if defined( DWHCI_ENABLE_DEBUG )
          EARLY_STARTUP_PRINT( "buffer size to transfer:%"PRIu32", transferred = %"PRIu32", short_response: %d\r\n",
            entry->buffer_size_to_transfer, transferred, short_response ? 1 : 0 )
        #endif
        // overwrite transferred when we've a transfer of 0 with
        // split complete and no short response
        if ( transferred == 0 && split_complete && ! short_response ) {
          transferred = requested;
        }
        // in case it's not a short response, we've to reduce the packets to
        // transfer
        if ( ! short_response ) {
          // if there is some leftover at the end, we have a modulo result and
          // have to transfer packets manually
          entry->buffer_size_to_transfer -= transferred;
        }
        #if defined( DWHCI_ENABLE_DEBUG )
          EARLY_STARTUP_PRINT( "buffer size to transfer:%"PRIu32", transferred = %"PRIu32"\r\n",
            entry->buffer_size_to_transfer, transferred )
        #endif
      }

      // set previous state to current state
      entry->previous_status = entry->status;

      // handle halt without transfer complete by checking for possible complete
      bool switch_to_next_state = false;
      // handle halt / complete
      if ( channel_halted || transfer_complete ) {
        // handle finished
        if (
          // treat setup status with transfer complete as done
          (
            DWHCI_QUEUE_CHANNEL_STATUS_SETUP == entry->status
            && transfer_complete
          )
          // treat ack status with transfer complete as done
          || (
            DWHCI_QUEUE_CHANNEL_STATUS_ACK == entry->status
            && transfer_complete
          )
          || (
            DWHCI_QUEUE_POLL_STATUS_DATA == entry->status
            && ( transfer_complete || channel_nack )
          // treat cancellation as finished
          ) || DWHCI_QUEUE_CANCEL == entry->status
          // treat poll cancellation as finished
          || DWHCI_QUEUE_POLL_STATUS_CANCEL == entry->status
          // data / ack cancellation retry handling
          || DWHCI_QUEUE_CHANNEL_STATUS_DATA_CANCEL_RETRY == entry->status
          || DWHCI_QUEUE_CHANNEL_STATUS_ACK_CANCEL_RETRY == entry->status
          // treat no remaining as finished
          || entry->buffer_size_to_transfer == 0
        ) {
          // debug output
          #if defined( DWHCI_ENABLE_DEBUG )
            EARLY_STARTUP_PRINT( "Continue with next state\r\n" )
          #endif
          // toggle switch to next state
          switch_to_next_state = true;
          // set final transferred size
          if (
            entry->status == DWHCI_QUEUE_CHANNEL_STATUS_DATA
            || entry->status == DWHCI_QUEUE_CHANNEL_STATUS_ACK
            || entry->status == DWHCI_QUEUE_POLL_STATUS_DATA
          ) {
            entry->transferred = entry->buffer_offset + transferred;
          }
          // debug output
          #if defined( DWHCI_ENABLE_DEBUG )
            EARLY_STARTUP_PRINT( "entry->transferred = %"PRIu32"\r\n", entry->transferred )
          #endif
          // reset buffer offset
          entry->buffer_offset = 0;
        } else {
          // debug output
          #if defined( DWHCI_ENABLE_DEBUG )
            if ( DWHCI_QUEUE_POLL_STATUS_DATA == entry->status ) {
              EARLY_STARTUP_PRINT( "Restart current state with remaining, %"PRIu32" / %"PRIu32", transfer_size: %"PRIx32"\r\n",
                remaining, entry->buffer_size_to_transfer, transfer_size )
            }
          #endif
          // increase buffer offset
          entry->buffer_offset += transferred;
        }
      }
      if (
        entry->status == DWHCI_QUEUE_CHANNEL_STATUS_DATA
        && ! switch_to_next_state
        && (
          (
            entry->buffer_size_to_transfer > 0
            && DWHCI_SPLIT_PHASE_NONE == entry->split_phase
          ) || (
            entry->buffer_size_to_transfer > 0
            && ( split_complete || transfer_complete )
          )
        )
      ) {
        // debug output
        #if defined( DWHCI_ENABLE_DEBUG )
          EARLY_STARTUP_PRINT( "entry->channel_data_state = %x\r\n", entry->channel_data_state )
        #endif
        entry->channel_data_state = DWHCI_CHANNEL_STATE_DATA0 == entry->channel_data_state
          ? DWHCI_CHANNEL_STATE_DATA1 : DWHCI_CHANNEL_STATE_DATA0;
        // debug output
        #if defined( DWHCI_ENABLE_DEBUG )
          EARLY_STARTUP_PRINT( "entry->channel_data_state = %x\r\n", entry->channel_data_state )
        #endif
      }
      // toggle poll state
      if (
        DWHCI_QUEUE_POLL_STATUS_DATA == entry->status
        && transfer_complete
      ) {
        entry->poll_state = DWHCI_CHANNEL_STATE_DATA0 == entry->poll_state
          ? DWHCI_CHANNEL_STATE_DATA1 : DWHCI_CHANNEL_STATE_DATA0;
      }
      // handle error
      if ( ! switch_to_next_state && entry->error ) {
        #if defined( DWHCI_ENABLE_DEBUG )
          EARLY_STARTUP_PRINT(
            "characteristic = %#"PRIx32", transfer_status = %#"PRIx32", split_control = %#"PRIx32"\r\n",
            mmio_read( PERIPHERAL_DWHCI_HOST_CHAN_CHARACTER( channel ) ),
            mmio_read( PERIPHERAL_DWHCI_HOST_CHAN_XFER_SIZE( channel ) ),
            mmio_read( PERIPHERAL_DWHCI_HOST_CHAN_SPLIT_CTRL( channel ) ) )
          EARLY_STARTUP_PRINT(
            "entry->error = %#x, entry->transfer_status = %#x, entry->status = %d, entry->previous_status = %d, entry->previous_transfer_status = %#x\r\n",
            entry->error, entry->transfer_status, entry->status, entry->previous_status, entry->previous_transfer_status )
        #endif
        if ( DWHCI_QUEUE_POLL_STATUS_DATA == entry->status ) {
          entry->status = DWHCI_QUEUE_POLL_STATUS_DONE;
        } else {
          entry->status = DWHCI_QUEUE_CHANNEL_STATUS_DONE;
        }
      }
      // handle switch to next
      if ( switch_to_next_state ) {
        // evaluate next state
        switch ( entry->status ) {
          case DWHCI_QUEUE_CHANNEL_STATUS_SETUP:
            const usb_control_message_t* entry_data = entry->data;
            // set next status depending on buffer length
            entry->status = entry_data->buffer_length
              ? DWHCI_QUEUE_CHANNEL_STATUS_DATA
              : DWHCI_QUEUE_CHANNEL_STATUS_ACK;
            break;
          case DWHCI_QUEUE_CHANNEL_STATUS_DATA:
            entry->status = DWHCI_QUEUE_CHANNEL_STATUS_ACK;
            break;
          case DWHCI_QUEUE_CHANNEL_STATUS_DATA_CANCEL_RETRY:
            entry->status = DWHCI_QUEUE_CHANNEL_STATUS_DATA;
            // reset split phase
            if ( entry->split_phase != DWHCI_SPLIT_PHASE_NONE ) {
              entry->split_phase = DWHCI_SPLIT_PHASE_SSPLIT;
            }
            break;
          case DWHCI_QUEUE_CHANNEL_STATUS_ACK:
            entry->status = DWHCI_QUEUE_CHANNEL_STATUS_DONE;
            break;
          case DWHCI_QUEUE_CHANNEL_STATUS_ACK_CANCEL_RETRY:
            entry->status = DWHCI_QUEUE_CHANNEL_STATUS_ACK;
            // reset split phase
            if ( entry->split_phase != DWHCI_SPLIT_PHASE_NONE ) {
              entry->split_phase = DWHCI_SPLIT_PHASE_SSPLIT;
            }
            break;
          case DWHCI_QUEUE_POLL_STATUS_DATA:
            entry->status = DWHCI_QUEUE_POLL_STATUS_ACK;
            break;
          case DWHCI_QUEUE_POLL_STATUS_ACK:
            entry->status = DWHCI_QUEUE_POLL_STATUS_DONE;
            break;
          case DWHCI_QUEUE_CANCEL:
            entry->status = DWHCI_QUEUE_CANCEL_DONE;
            break;
          case DWHCI_QUEUE_POLL_STATUS_CANCEL:
            // continue with ack
            entry->status = DWHCI_QUEUE_POLL_STATUS_ACK;
            // reset split phase
            if ( entry->split_phase != DWHCI_SPLIT_PHASE_NONE ) {
              entry->split_phase = DWHCI_SPLIT_PHASE_SSPLIT;
            }
            // fake a nack
            entry->error = LIBUSB_TRANSFER_ERROR_NO_ACKNOWLEDGE;
            break;
          default:
            #if defined( DWHCI_ENABLE_DEBUG )
              EARLY_STARTUP_PRINT( "Unknown status request for channel %"PRIu32"\r\n", channel )
            #endif
            // skip rest
            continue;
        }
        // set flag and skip
        entry->continue_after_interrupt = true;
        continue;
      }
      // continue with new step
      if ( HCD_RESPONSE_OK != dwhci_channel_async_continue( entry ) ) {
        #if defined( DWHCI_ENABLE_DEBUG )
          EARLY_STARTUP_PRINT( "Failed to continue\r\n" )
        #endif
      }
      // print cipt
      #if defined( DWHCI_ENABLE_DEBUG )
        EARLY_STARTUP_PRINT( "cipt = %#"PRIx32"\r\n", cipt )
      #endif
    }
  }
  // Handle stuff after interrupt handling
  // iterate over channels again with continue with delay or later
  for ( uint32_t channel = 0; channel < configuration.channel.count; channel++ ) {
    // handle no channel interrupt
    if ( ! ( channel_interrupt & ( 1U << channel ) ) ) {
      continue;
    }
    #if defined( DWHCI_ENABLE_DEBUG )
      EARLY_STARTUP_PRINT( "channel = %"PRIu32"\r\n", channel )
    #endif
    // get queue entry matching to channel
    channel_queue_entry_t* entry;
    const response_t result = dwhci_queue_get_active_by_channel( ( uint8_t )channel, &entry );
    if ( HCD_RESPONSE_OK != result ) {
      // debug output
      #if defined( DWHCI_ENABLE_DEBUG )
        EARLY_STARTUP_PRINT( "No queued entry found for channel %"PRIu32"\r\n", channel )
      #endif
      // skip rest
      continue;
    }
    // handle no retry / continue
    if ( entry->dwhci.retry_in_micro_frames == DWHCI_MICRO_FRAME_DELAY_RETRY_INVALID && ! entry->continue_after_interrupt ) {
      continue;
    }
    // handle retry in micro frames
    if ( entry->dwhci.retry_in_micro_frames != DWHCI_MICRO_FRAME_DELAY_RETRY_INVALID ) {
      // handle possible wait for next uframe
      entry->dwhci.current_frame_num = mmio_read( PERIPHERAL_DWHCI_HOST_FRM_NUM );
      // calculate passed frames
      uint16_t start = entry->dwhci.start_frame_num & 0x3FFF;
      if ( entry->dwhci.previous_current_frame_num ) {
        start = entry->dwhci.previous_current_frame_num & 0x3FFF;
      }
      const uint16_t current = entry->dwhci.current_frame_num & 0x3FFF;
      const uint16_t passed_micro_frames = ( current - start ) & 0x3FFF;
      const uint16_t micro_frames_to_wait = entry->dwhci.retry_in_micro_frames >= passed_micro_frames ?
        ( uint16_t )entry->dwhci.retry_in_micro_frames - passed_micro_frames : 0;
      // restart flag
      bool restart;
      // handle more than 4 uframes as restart for polling
      if ( DWHCI_QUEUE_POLL_STATUS_DATA == entry->status ) {
        restart = 4 <= passed_micro_frames;
      // handle one frame difference as restart for the rest
      } else {
        uint16_t start_frame = entry->dwhci.start_frame_num & 0x3FFF;
        uint16_t current_frame = entry->dwhci.current_frame_num & 0x3FFF;
        if ( PORT_SPEED_HIGH == configuration.host_port_speed ) {
          start_frame >>= 3;
          current_frame >>= 3;
        }
        restart = start_frame != current_frame;
      }
      // reset retry again
      entry->dwhci.retry_in_micro_frames = DWHCI_MICRO_FRAME_DELAY_RETRY_INVALID;
      // handle csplit retry or 2 is greater passed micro frames
      if (
        ! restart
        && (
          entry->dwhci.previous_current_frame_num
          || 1 >= micro_frames_to_wait
        )
      ) {
        // evaluate target frame
        uint16_t target_frame = current + 1;
        if ( DWHCI_SPLIT_PHASE_CSPLIT == entry->split_phase ) {
          // read out split ctrl, set complete split and write it back
          uint32_t split_control = mmio_read( PERIPHERAL_DWHCI_HOST_CHAN_SPLIT_CTRL( channel ) );
          split_control |= HCD_DWHCI_CHAN_SPLIT_CONTROL_COMPLETE_SPLIT( 1 );
          mmio_write( PERIPHERAL_DWHCI_HOST_CHAN_SPLIT_CTRL( channel ), split_control );
        }
        // write transfer size
        entry->dwhci.previous_current_frame_num = mmio_read( PERIPHERAL_DWHCI_HOST_FRM_NUM );
        // read character and enable it again
        uint32_t characteristic = mmio_read( PERIPHERAL_DWHCI_HOST_CHAN_CHARACTER( channel ) );
        // mask out disable and odd frame and enable it
        characteristic &= ~( HCD_DWHCI_CHAN_CHARACTER_DISABLE( 1 ) | HCD_DWHCI_CHAN_CHARACTER_ODD_FRAME( 1 ) );
        characteristic |= HCD_DWHCI_CHAN_CHARACTER_ENABLE( 1 ) | HCD_DWHCI_CHAN_CHARACTER_ODD_FRAME( target_frame & 1 );
        // write back characteristic
        mmio_write( PERIPHERAL_DWHCI_HOST_CHAN_CHARACTER( channel ), characteristic );
        // save first csplit
        if ( ! entry->dwhci.first_csplit ) {
          entry->dwhci.first_csplit = target_frame;
        }
        // skip rest
        continue;
      }
      // handle a bunch of micro frames to wait
      if ( ! restart && micro_frames_to_wait ) {
        // schedule at start of frame
        dwhci_schedule_at_start_of_frame(
          ( start + micro_frames_to_wait - 1 ) & 0x3FFF,
          ( start + micro_frames_to_wait ) & 0x3FFF,
          mmio_read( PERIPHERAL_DWHCI_HOST_CHAN_CHARACTER( channel ) ),
          mmio_read( PERIPHERAL_DWHCI_HOST_CHAN_SPLIT_CTRL( channel ) )
            | HCD_DWHCI_CHAN_SPLIT_CONTROL_COMPLETE_SPLIT( 1 ),
          entry
        );
        // skip rest
        continue;
      }
      // handle missed window in data polling
      if ( DWHCI_QUEUE_POLL_STATUS_DATA == entry->status ) {
        #if defined( DWHCI_ENABLE_DEBUG )
          EARLY_STARTUP_PRINT( "Polling timed out\r\n" )
        #endif
        // fake a nack and status done
        entry->error |= LIBUSB_TRANSFER_ERROR_NO_ACKNOWLEDGE;
        entry->status = DWHCI_QUEUE_POLL_STATUS_DONE;
        // continue with channel
        dwhci_channel_async_continue( entry );
        // skip rest
        continue;
      }
      // restart ssplit
      // get now
      const uint16_t now = mmio_read( PERIPHERAL_DWHCI_HOST_FRM_NUM ) & 0x3FFF;
      // calculate regular ssplit
      uint16_t next_ssplit = ( now + 1 ) & 0x3FFF;
      // get uframe in frame
      const uint8_t uframe_in_frame = now & 0x7;
      // handle wait
      if ( PORT_SPEED_HIGH == configuration.host_port_speed && 1 < uframe_in_frame ) {
        next_ssplit = ( now + ( 8 - uframe_in_frame ) ) & 0x3FFF;
      }
      // reset structure
      entry->split_phase = DWHCI_SPLIT_PHASE_SSPLIT;
      entry->dwhci.previous_current_frame_num = 0;
      // when to enable
      const uint16_t arm_uframe = ( next_ssplit - 1 ) & 0x3FFF;
      // write split ctrl
      mmio_write( PERIPHERAL_DWHCI_HOST_CHAN_SPLIT_CTRL( channel ),
        entry->dwhci.split_control );
      // write transfer size
      mmio_write( PERIPHERAL_DWHCI_HOST_CHAN_XFER_SIZE( channel ),
        entry->dwhci.transfer_data );
      // set channel dma address
      mmio_write( PERIPHERAL_DWHCI_HOST_HOST_CHAN_DMA_ADDR( entry->channel ),
        entry->dwhci.dma_address );
      // handle now
      if ( arm_uframe == now ) {
        // read character and enable it again
        uint32_t characteristic = entry->dwhci.characteristic;
        // mask out disable and odd frame
        characteristic &= ~( HCD_DWHCI_CHAN_CHARACTER_DISABLE( 1 )
          | HCD_DWHCI_CHAN_CHARACTER_ODD_FRAME( 1 ) );
        // enable it with schedule to next frame
        characteristic |= HCD_DWHCI_CHAN_CHARACTER_ENABLE( 1 )
          | HCD_DWHCI_CHAN_CHARACTER_ODD_FRAME( next_ssplit & 1 );
        // write back characteristic
        mmio_write( PERIPHERAL_DWHCI_HOST_CHAN_CHARACTER( channel ), characteristic );
        // write back
        entry->dwhci.start_frame_num = next_ssplit;
      } else {
        dwhci_schedule_at_start_of_frame(
          arm_uframe,
          next_ssplit,
          entry->dwhci.characteristic,
          entry->dwhci.split_control,
          entry
        );
      }
      // skip rest
      continue;
    }
    // reset flag
    entry->continue_after_interrupt = false;
    // continue with next state
    if ( HCD_RESPONSE_OK != dwhci_channel_async_continue( entry ) ) {
      #if defined( DWHCI_ENABLE_DEBUG )
        EARLY_STARTUP_PRINT( "Failed to continue\r\n" )
      #endif
    }
  }
  // mark interrupts as handled
  _syscall_interrupt_handled();
}
