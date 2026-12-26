#pragma once

#include <ntifs.h>
#include <ntddk.h>

#define ALLOC_TAG 'AFlt'

extern "C" {
    NTSTATUS ObReferenceObjectByName(
        PUNICODE_STRING ObjectName,
        ULONG Attributes,
        PACCESS_STATE AccessState,
        ACCESS_MASK DesiredAccess,
        POBJECT_TYPE ObjectType,
        KPROCESSOR_MODE AccessMode,
        PVOID ParseContext,
        PVOID* Object );

    extern POBJECT_TYPE* IoDriverObjectType;

    PCHAR PsGetProcessImageFileName( PEPROCESS Process );
}

namespace global {
    namespace filter {
        inline PDRIVER_OBJECT driver_object = nullptr;
    }
}
