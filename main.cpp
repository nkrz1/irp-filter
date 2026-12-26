#include "stdafx.h"
#include "filter/filter.h"
#include "demo/demo.h"

extern "C" {

    VOID UnloadDriver( PDRIVER_OBJECT DriverObject ) {
        UNREFERENCED_PARAMETER( DriverObject );

        // unload with filters still attached leaves dead devices in the stack
        common_filter::detach_all();
    }

    NTSTATUS DriverInitialize( PDRIVER_OBJECT DriverObject, PUNICODE_STRING RegistryPath ) {
        UNREFERENCED_PARAMETER( RegistryPath );

        global::filter::driver_object = DriverObject;

        common_filter::setup_filter_driver( DriverObject );
        demo::initialize();

        DriverObject->DriverUnload = UnloadDriver;
        return STATUS_SUCCESS;
    }

    NTSTATUS DriverEntry( PDRIVER_OBJECT DriverObject, PUNICODE_STRING RegistryPath ) {
        return DriverInitialize( DriverObject, RegistryPath );
    }
}
