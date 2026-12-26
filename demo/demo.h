#pragma once
#include "../stdafx.h"
#include "../filter/filter.h"

namespace demo {

    inline const char g_blocked_image[] = "notepad.exe";

    inline bool image_equals( const char* image, const char* wanted ) {
        if ( !image || !wanted ) return false;
        for ( int i = 0; ; i++ ) {
            char a = image[ i ];
            char b = wanted[ i ];
            if ( a >= 'A' && a <= 'Z' ) a += 'a' - 'A';
            if ( b >= 'A' && b <= 'Z' ) b += 'a' - 'A';
            if ( a != b ) return false;
            if ( a == 0 ) return true;
        }
    }

    typedef struct _DEMO_CONTEXT {
        PVOID Buffer;
        ULONG BufferLength;
        ULONG IoControlCode;
    } DEMO_CONTEXT, *PDEMO_CONTEXT;

    static NTSTATUS ioctl_completion( PDEVICE_OBJECT DeviceObject, PIRP Irp, PVOID Context ) {
        UNREFERENCED_PARAMETER( DeviceObject );

        PDEMO_CONTEXT ctx = reinterpret_cast<PDEMO_CONTEXT>( Context );
        if ( !ctx ) return STATUS_SUCCESS;

        DbgPrint( "[irp-filter] IOCTL 0x%08X done: status=0x%08X info=%llu\n", ctx->IoControlCode, Irp->IoStatus.Status, ( unsigned long long )Irp->IoStatus.Information );

        if ( NT_SUCCESS( Irp->IoStatus.Status ) && ctx->Buffer && Irp->IoStatus.Information > 0 ) {
            DbgPrint( "[irp-filter] output[0] = 0x%02X\n", ( ( PUCHAR )ctx->Buffer )[ 0 ] );
        }

        ExFreePoolWithTag( ctx, ALLOC_TAG );
        return STATUS_SUCCESS;
    }

    static BOOLEAN pre_dispatch_create( PDEVICE_OBJECT FilterDevice, PDEVICE_OBJECT LowerDevice, PIRP Irp ) {
        UNREFERENCED_PARAMETER( FilterDevice );
        UNREFERENCED_PARAMETER( LowerDevice );

        PIO_STACK_LOCATION stack = Irp->Tail.Overlay.CurrentStackLocation;
        PCHAR image = PsGetProcessImageFileName( PsGetCurrentProcess() );
        HANDLE pid  = PsGetCurrentProcessId();

        PUNICODE_STRING name = nullptr;
        if ( stack->FileObject ) name = &stack->FileObject->FileName;

        if ( name && name->Buffer ) {
            DbgPrint( "[irp-filter] CREATE \"%wZ\" pid=%lu image=%s\n", name, ( ULONG )( ULONG_PTR )pid, image ? image : "?" );
        }

        if ( image && image_equals( image, g_blocked_image ) ) {
            DbgPrint( "[irp-filter] CREATE denied for %s (pid=%lu)\n", image, ( ULONG )( ULONG_PTR )pid );

            // return TRUE without completing and the caller waits forever
            Irp->IoStatus.Status      = STATUS_ACCESS_DENIED;
            Irp->IoStatus.Information = 0;
            IofCompleteRequest( Irp, IO_NO_INCREMENT );
            return TRUE;
        }

        return FALSE;
    }

    static BOOLEAN pre_dispatch_ioctl( PDEVICE_OBJECT FilterDevice, PDEVICE_OBJECT LowerDevice, PIRP Irp ) {
        UNREFERENCED_PARAMETER( FilterDevice );

        PIO_STACK_LOCATION stack = Irp->Tail.Overlay.CurrentStackLocation;

        // overwrite this and the filter below us never gets its completion
        if ( stack->CompletionRoutine != nullptr ) return FALSE;

        PDEMO_CONTEXT ctx = reinterpret_cast<PDEMO_CONTEXT>( ExAllocatePool2( POOL_FLAG_NON_PAGED, sizeof( DEMO_CONTEXT ), ALLOC_TAG ) );
        if ( !ctx ) return FALSE;

        RtlZeroMemory( ctx, sizeof( DEMO_CONTEXT ) );
        ctx->Buffer        = Irp->AssociatedIrp.SystemBuffer;
        ctx->BufferLength  = stack->Parameters.DeviceIoControl.OutputBufferLength;
        ctx->IoControlCode = stack->Parameters.DeviceIoControl.IoControlCode;

        // copy_stack must run before setting completion or lower gets corrupted params
        common_filter::copy_stack( Irp );
        stack->CompletionRoutine = ioctl_completion;
        stack->Context           = ctx;
        stack->Control           = SL_INVOKE_ON_SUCCESS | SL_INVOKE_ON_ERROR | SL_INVOKE_ON_CANCEL;

        // do not touch irp after this call
        IofCallDriver( LowerDevice, Irp );
        return TRUE;
    }

    inline void initialize() {
        if ( !global::filter::driver_object ) return;

        common_filter::GENERIC_FILTER_EXTENSION::pre_dispatch_fn dispatch_table[ IRP_MJ_MAXIMUM_FUNCTION + 1 ] = {};
        dispatch_table[ IRP_MJ_CREATE ]         = pre_dispatch_create;
        dispatch_table[ IRP_MJ_DEVICE_CONTROL ] = pre_dispatch_ioctl;

        int count = common_filter::attach_to_driver( global::filter::driver_object, L"\\Driver\\Null", dispatch_table );
        DbgPrint( "[irp-filter] attached %d filter device(s) to \\Driver\\Null\n", count );
    }

}
