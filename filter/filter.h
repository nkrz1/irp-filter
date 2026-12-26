#pragma once
#include "../stdafx.h"

namespace common_filter {

    static constexpr int MAX_INTERCEPT = IRP_MJ_MAXIMUM_FUNCTION + 1;

    inline void copy_stack( PIRP irp ) {
        PIO_STACK_LOCATION current = irp->Tail.Overlay.CurrentStackLocation;
        PIO_STACK_LOCATION next = current - 1;
        *next = *current;
        next->Control = 0;
    }

    struct GENERIC_FILTER_EXTENSION {
        PDEVICE_OBJECT TargetDevice;
        PDEVICE_OBJECT LowerDevice;
        PDEVICE_OBJECT SelfDevice;
        LIST_ENTRY     Link;

        typedef BOOLEAN ( *pre_dispatch_fn )( PDEVICE_OBJECT FilterDevice,
                                              PDEVICE_OBJECT LowerDevice,
                                              PIRP Irp );
        pre_dispatch_fn pre_dispatch[ MAX_INTERCEPT ];
    };

    inline LIST_ENTRY g_filter_list = { &g_filter_list, &g_filter_list };
    inline KSPIN_LOCK g_filter_lock = 0;

    inline NTSTATUS generic_dispatch( PDEVICE_OBJECT DeviceObject, PIRP Irp ) {
        __try {
            auto ext = reinterpret_cast<GENERIC_FILTER_EXTENSION*>( DeviceObject->DeviceExtension );

            if ( !ext || !ext->LowerDevice ) {
                Irp->IoStatus.Status      = STATUS_INVALID_DEVICE_REQUEST;
                Irp->IoStatus.Information = 0;
                IofCompleteRequest( Irp, IO_NO_INCREMENT );
                return STATUS_INVALID_DEVICE_REQUEST;
            }

            PIO_STACK_LOCATION stack = Irp->Tail.Overlay.CurrentStackLocation;
            UCHAR major = stack->MajorFunction;

            if ( major < MAX_INTERCEPT && ext->pre_dispatch[ major ] ) {
                BOOLEAN handled = ext->pre_dispatch[ major ]( DeviceObject, ext->LowerDevice, Irp );
                // irp can already be freed by lower driver when handler returns TRUE
                if ( handled ) return STATUS_SUCCESS;
            }

            // lower reads its params from here so skip without moving bugchecks
            Irp->CurrentLocation++;
            Irp->Tail.Overlay.CurrentStackLocation++;
            return IofCallDriver( ext->LowerDevice, Irp );

        } __except ( EXCEPTION_EXECUTE_HANDLER ) {

            Irp->IoStatus.Status      = STATUS_INVALID_DEVICE_REQUEST;
            Irp->IoStatus.Information = 0;
            IofCompleteRequest( Irp, IO_NO_INCREMENT );
            return STATUS_INVALID_DEVICE_REQUEST;
        }
    }

    inline PDEVICE_OBJECT attach_filter( PDRIVER_OBJECT FilterDriver, PDEVICE_OBJECT TargetDevice, GENERIC_FILTER_EXTENSION::pre_dispatch_fn* pre_dispatch_table = nullptr ) {
        if ( !FilterDriver || !TargetDevice ) return nullptr;

        PDEVICE_OBJECT filterDevice = nullptr;
        NTSTATUS status = IoCreateDevice( FilterDriver, sizeof( GENERIC_FILTER_EXTENSION ), nullptr, TargetDevice->DeviceType, 0, FALSE, &filterDevice );

        if ( !NT_SUCCESS( status ) || !filterDevice ) return nullptr;

        auto ext = reinterpret_cast<GENERIC_FILTER_EXTENSION*>( filterDevice->DeviceExtension );

        RtlZeroMemory( ext, sizeof( GENERIC_FILTER_EXTENSION ) );
        ext->SelfDevice   = filterDevice;
        ext->TargetDevice = TargetDevice;

        if ( pre_dispatch_table ) {
            for ( int i = 0; i < MAX_INTERCEPT; i++ )
                ext->pre_dispatch[ i ] = pre_dispatch_table[ i ];
        }

        ext->LowerDevice = IoAttachDeviceToDeviceStack( filterDevice, TargetDevice );

        if ( !ext->LowerDevice ) {
            IoDeleteDevice( filterDevice );
            return nullptr;
        }

        // missing io flags break buffered and direct requests on the target
        filterDevice->Flags |= TargetDevice->Flags & ( DO_BUFFERED_IO | DO_DIRECT_IO );
        filterDevice->Flags &= ~DO_DEVICE_INITIALIZING;

        KIRQL irql = KeAcquireSpinLockRaiseToDpc( &g_filter_lock );
        InsertTailList( &g_filter_list, &ext->Link );
        KeReleaseSpinLock( &g_filter_lock, irql );

        return filterDevice;
    }

    inline void detach_all() {
        for ( ;; ) {
            KIRQL irql = KeAcquireSpinLockRaiseToDpc( &g_filter_lock );
            if ( IsListEmpty( &g_filter_list ) ) {
                KeReleaseSpinLock( &g_filter_lock, irql );
                break;
            }
            PLIST_ENTRY entry = RemoveHeadList( &g_filter_list );
            KeReleaseSpinLock( &g_filter_lock, irql );

            auto ext = CONTAINING_RECORD( entry, GENERIC_FILTER_EXTENSION, Link );
            PDEVICE_OBJECT self = ext->SelfDevice;
            // detach first else delete leaves a dead device in the stack and bugchecks
            if ( ext->LowerDevice ) IoDetachDevice( ext->LowerDevice );
            if ( self ) IoDeleteDevice( self );
        }
    }

    inline int attach_to_driver( PDRIVER_OBJECT FilterDriver, const wchar_t* driver_name, GENERIC_FILTER_EXTENSION::pre_dispatch_fn* pre_dispatch_table ) {
        if ( !FilterDriver || !driver_name ) return 0;

        UNICODE_STRING u_name;
        RtlInitUnicodeString( &u_name, driver_name );

        PDRIVER_OBJECT driver_object = nullptr;
        NTSTATUS status = ObReferenceObjectByName( &u_name, OBJ_CASE_INSENSITIVE, nullptr, 0, *IoDriverObjectType, KernelMode, nullptr, reinterpret_cast<PVOID*>( &driver_object ) );

        if ( !NT_SUCCESS( status ) || !driver_object ) return 0;

        int count = 0;
        __try {
            for ( PDEVICE_OBJECT device = driver_object->DeviceObject; device; device = device->NextDevice ) {
                if ( attach_filter( FilterDriver, device, pre_dispatch_table ) )
                    count++;
            }
        } __except ( EXCEPTION_EXECUTE_HANDLER ) {}

        ObDereferenceObject( driver_object );
        return count;
    }

    inline void setup_filter_driver( PDRIVER_OBJECT FilterDriver ) {
        if ( !FilterDriver ) return;
        for ( int i = 0; i <= IRP_MJ_MAXIMUM_FUNCTION; i++ )
            FilterDriver->MajorFunction[ i ] = generic_dispatch;

        g_filter_lock = 0;
    }

}
