using System;
using System.Globalization;
using System.Threading;
using System.Threading.Tasks;
using Windows.Devices.Bluetooth;
using Windows.Devices.Bluetooth.Advertisement;
using Windows.Devices.Enumeration;

// Usage:
//   pair <12-hex-MAC>     discover the pen (via the nxbt pen shim) and bond it
//   unpair <12-hex-MAC>   remove the bond
//
// The address is passed on the command line on purpose; no device address is
// compiled into this utility or stored in the repository.
class Program
{
    static async Task<int> Main(string[] args)
    {
        if (args.Length < 2 || (args[0] != "pair" && args[0] != "unpair"))
        {
            Console.WriteLine("usage: pair <pair|unpair> <12-hex-MAC>");
            return 2;
        }
        string hex = args[1].Replace(":", "").Replace("-", "").Replace(" ", "");
        if (hex.Length != 12 || !ulong.TryParse(hex, NumberStyles.HexNumber, CultureInfo.InvariantCulture, out ulong addr))
        {
            Console.WriteLine("invalid address");
            return 2;
        }

        // Brief scan so BTHPORT caches the synthetic legacy advertisement that
        // nxbt injects for the pen while Windows is scanning.
        var found = new TaskCompletionSource<bool>();
        var watcher = new BluetoothLEAdvertisementWatcher
        {
            ScanningMode = BluetoothLEScanningMode.Passive,
            AllowExtendedAdvertisements = true
        };
        watcher.Received += (s, e) => { if (e.BluetoothAddress == addr) found.TrySetResult(true); };
        watcher.Start();
        await Task.WhenAny(found.Task, Task.Delay(4000));
        watcher.Stop();

        var dev = await BluetoothLEDevice.FromBluetoothAddressAsync(addr, BluetoothAddressType.Public).AsTask();
        if (dev == null)
        {
            Console.WriteLine("NO_DEVICE (is PenShim=1, PenLo/PenHi set, and the pen awake on the charger?)");
            return 1;
        }
        Console.WriteLine($"DEV name='{dev.Name}' id='{dev.DeviceId}' status={dev.ConnectionStatus}");
        try
        {
            var di = await DeviceInformation.CreateFromIdAsync(dev.DeviceId).AsTask();
            if (di == null) { Console.WriteLine("NO_DEVICEINFO"); return 1; }
            Console.WriteLine($"DI paired={di.Pairing.IsPaired} canpair={di.Pairing.CanPair}");
            if (args[0] == "unpair")
            {
                var ur = await di.Pairing.UnpairAsync().AsTask();
                Console.WriteLine("UNPAIR status=" + ur.Status);
                return ur.Status.ToString() == "Unpaired" ? 0 : 1;
            }
            if (!di.Pairing.IsPaired)
            {
                var custom = di.Pairing.Custom;
                custom.PairingRequested += (s, a) =>
                {
                    Console.WriteLine($"PAIRREQ kind={a.PairingKind} dev='{a.DeviceInformation.Name}'");
                    try { a.Accept(); } catch (Exception ex) { Console.WriteLine("ACCEPT_ERR " + ex.Message); }
                };
                var t = custom.PairAsync(DevicePairingKinds.ConfirmOnly, DevicePairingProtectionLevel.None).AsTask();
                if (await Task.WhenAny(t, Task.Delay(20000)) != t) { Console.WriteLine("PAIR timeout"); return 1; }
                Console.WriteLine("PAIR status=" + t.Result.Status);
            }
            di = await DeviceInformation.CreateFromIdAsync(dev.DeviceId).AsTask();
            Console.WriteLine($"AFTER paired={di?.Pairing.IsPaired}");
            return di != null && di.Pairing.IsPaired ? 0 : 1;
        }
        catch (Exception ex)
        {
            Console.WriteLine("ERR " + ex.Message);
            return 1;
        }
        finally
        {
            dev.Dispose();
        }
    }
}
