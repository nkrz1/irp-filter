# irp-filter

A small Windows kernel driver that filters I/O without hooks.

`irp-filter` creates a real filter device object and attaches it on top of an existing device stack with `IoAttachDeviceToDeviceStack`. Each IRP that reaches the filter goes to an optional handler per major function. The driver sees the request before the lower driver and sees the answer before the caller.

No code is patched. No inline hook is installed. No driver image is modified. Removing the filter is a normal detach.

## Why use a filter instead of a hook

| Hook (inline / IAT / syscall) | Attach filter |
| --- | --- |
| Patches executable memory | No code change in any driver |
| Breaks on driver updates and integrity checks | Uses the documented PnP/IRP stack |
| Can corrupt the original instruction stream | IRP passes through the normal stack |
| Removal needs a careful unpatch | `IoDetachDevice` + `IoDeleteDevice` |
| One hook per function | One handler per major function or IOCTL |

A filter stays outside `ntoskrnl`, `disk.sys`, `tcpip.sys` and the other targets. That makes it stable across Windows updates and easy to unload.

## Why it is stable

The driver never writes to the memory of another driver. It does not patch code bytes, does not rewrite function pointers and does not change any dispatch routine of a target. It only creates its own device object and puts it in the I/O stack.

This has three effects:

- **No integrity issue.** Driver integrity checks, PatchGuard, code integrity scans and anti-cheat checks that look at the code pages of loaded drivers see the original, unmodified images. There is nothing to find because nothing was changed.
- **No corruption.** An inline hook overwrites instructions of a live function and can break when the target driver is updated, when another hook sits on the same bytes, or when a thread executes the patched area. A filter does not touch those bytes. The request simply passes through a normal device in the stack.
- **Clean load and unload.** Removing the filter is `IoDetachDevice` + `IoDeleteDevice`. No byte has to be restored and no code page has to be checked for a pending thread.

Most BSODs caused by hooks come from a bad patch, a wrong jump or an unpatched byte on unload. With an attach filter those failure modes do not exist. The only rules to follow are the normal IRP rules, listed in the notes at the end.

## What it does

- `common_filter::attach_filter(Driver, TargetDevice, table)` - create a filter device and attach it to one target device.
- `common_filter::attach_to_driver(DriverObject, L"\\Driver\\name", table)` - attach to every device of a named driver.
- `common_filter::detach_all()` - detach and delete every filter device (call on unload).
- `common_filter::generic_dispatch` - default dispatch of the filter driver. It calls the handler of the current major function, or passes the IRP down unchanged.
- `pre_dispatch_fn` table - one callback per `IRP_MJ_*`. A callback returns `TRUE` when it owns the IRP, or `FALSE` to pass it through.

Two demos ship in `demo/demo.h` (attached to `\Driver\Null`, a safe built-in device):

1. `pre_dispatch_create` - logs each open and denies it for one image name (`notepad.exe`).
2. `pre_dispatch_ioctl` - logs each IOCTL, then sets a completion routine where the output buffer can be rewritten before the caller receives it.

## Usage

```cpp
#include "filter/filter.h"

static BOOLEAN on_device_control( PDEVICE_OBJECT Filter, PDEVICE_OBJECT Lower, PIRP Irp ) {
    PIO_STACK_LOCATION stack = IoGetCurrentIrpStackLocation( Irp );

    // Example: deny one IOCTL.
    if ( stack->Parameters.DeviceIoControl.IoControlCode == MY_IOCTL ) {
        Irp->IoStatus.Status = STATUS_ACCESS_DENIED;
        Irp->IoStatus.Information = 0;
        IofCompleteRequest( Irp, IO_NO_INCREMENT );
        return TRUE;
    }
    return FALSE;
}

// DriverEntry
global::filter::driver_object = DriverObject;
common_filter::setup_filter_driver( DriverObject );

common_filter::pre_dispatch_fn table[ IRP_MJ_MAXIMUM_FUNCTION + 1 ] = {};
table[ IRP_MJ_DEVICE_CONTROL ] = on_device_control;

common_filter::attach_to_driver( DriverObject, L"\\Driver\\disk", table );
DriverObject->DriverUnload = UnloadDriver;

// UnloadDriver
common_filter::detach_all();
```

### Rewrite an answer (completion routine)

```cpp
IoCopyCurrentIrpStackLocationToNext( Irp );
IoSetCompletionRoutine( Irp, my_completion, ctx, TRUE, TRUE, TRUE );
IofCallDriver( LowerDevice, Irp );
return TRUE;
```

`my_completion` runs after the lower driver finishes and before the caller gets the IRP. Change the output buffer there.

## Build

Requirements:

- Visual Studio 2022 or newer with the C++ workload
- Windows Driver Kit (WDK) with kernel headers (`km` folder)
- Windows SDK 10.0.28000.0 (or set `WindowsTargetPlatformVersion` in the `.vcxproj` to your installed WDK version)

Open `irp-filter.vcxproj`, select `Release | x64`, then Build. The output is `x64\Release\irp-filter.sys`.

Command line:

```
msbuild irp-filter\irp-filter.vcxproj /p:Configuration=Release /p:Platform=x64
```

The `.vcxproj` disables signing and API validation so it builds without a certificate. Sign the driver before you load it.

## Test it

1. Build and sign `irp-filter.sys`.
2. Load it with a kernel debugger or a service, for example: `sc create irp-filter type= kernel binPath= C:\path\irp-filter.sys` then `sc start irp-filter`.
3. Read the debug output (`DbgView`, `WinDbg`, or `DebugView` with the filter set to `irp-filter`).
4. Unload it with `sc stop irp-filter`.

## Requirements to run it

The driver only works when two conditions are met:

- **The `.sys` must be signed.** Windows loads a kernel driver only if its signature is valid on the machine (test signing with a test certificate or a real signed driver with an EV / WHQL certificate). An unsigned build loads nowhere. The build here disables signing so it compiles without a certificate, but you must sign the result before loading it.
- **The driver must be started as a Windows service.** A kernel driver is not a normal program. You register it with the Service Control Manager (`sc create` or the `CreateService` API) and start it (`sc start` or `StartService`). The SCM loads the `.sys` into the kernel and calls `DriverEntry`. Without that it does nothing.

Example:

```
sc create irp-filter type= kernel binPath= C:\path\irp-filter.sys
sc start irp-filter
sc stop irp-filter
```

## Notes

- The framework is non-invasive for the target stack, but a handler must follow the IRP rules: never touch the IRP after `IofCallDriver` if the lower driver may complete it, complete the IRP yourself when you return `TRUE`, and free any context you allocate.
- Some stacks (network, file system) have special rules for `CompletionRoutine` and stack size. Test each target.
- For commercial use, sign the driver with an EV or WHQL-tested certificate. This project is for education and research.

## Disclaimer

This project is published for education and research only. I am not responsible for what you do with it. I am not responsible for any ban, ban evasion, damage, data loss, system instability or legal consequence caused by using this code or a modified version of it. You load it on your own machine at your own risk and you are responsible for following the law and the terms of any software or service you use it with.
