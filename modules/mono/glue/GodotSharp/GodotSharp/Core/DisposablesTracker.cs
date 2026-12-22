using System;
using System.Collections.Concurrent;
using System.Collections.Generic;
using System.Runtime.InteropServices;
using System.Threading;
using Godot.NativeInterop;

#nullable enable

namespace Godot
{
    internal static class DisposablesTracker
    {
        [UnmanagedCallersOnly]
        internal static void OnGodotShuttingDown()
        {
            try
            {
                OnGodotShuttingDownImpl();
            }
            catch (Exception e)
            {
                ExceptionUtils.LogException(e);
            }
        }

        private static void OnGodotShuttingDownImpl()
        {
            bool isStdoutVerbose;

            try
            {
                isStdoutVerbose = OS.IsStdOutVerbose();
            }
            catch (ObjectDisposedException)
            {
                // OS singleton already disposed. Maybe OnUnloading was called twice.
                isStdoutVerbose = false;
            }

            if (isStdoutVerbose)
                GD.Print("Unloading: Disposing tracked instances...");

            // Dispose Godot Objects first, and only then dispose other disposables
            // like StringName, NodePath, Godot.Collections.Array/Dictionary, etc.
            // The Godot Object Dispose() method may need any of the later instances.

            foreach (WeakReference<GodotObject> item in GodotObjectInstances.Keys)
            {
                if (item.TryGetTarget(out GodotObject? self))
                    self.Dispose();
            }

            for (int slot = 1; TryGetDisposable(slot, out IDisposable? self); slot++)
                self?.Dispose();

            FinalizedNativeValues.ReleaseAll();

            if (isStdoutVerbose)
                GD.Print("Unloading: Finished disposing tracked instances.");
        }

        private static ConcurrentDictionary<WeakReference<GodotObject>, byte> GodotObjectInstances { get; } =
            new();

        // StringName, NodePath, collections and Variants come and go by the hundred every frame, so they share a
        // table of weak handles that are pointed at the next instance instead of being freed. Slot 0 is never used.
        private static readonly object _slotsLock = new();
        private static readonly Stack<int> _freeSlots = new();
        private static GCHandle[] _slots = new GCHandle[1024];
        private static int _slotCount = 1;

        public static WeakReference<GodotObject> RegisterGodotObject(GodotObject godotObject)
        {
            var weakReferenceToSelf = new WeakReference<GodotObject>(godotObject);
            GodotObjectInstances.TryAdd(weakReferenceToSelf, 0);
            return weakReferenceToSelf;
        }

        public static int RegisterDisposable(IDisposable disposable)
        {
            lock (_slotsLock)
            {
                if (_freeSlots.TryPop(out int slot))
                {
                    _slots[slot].Target = disposable;
                    return slot;
                }

                if (_slotCount == _slots.Length)
                    Array.Resize(ref _slots, _slotCount * 2);

                _slots[_slotCount] = GCHandle.Alloc(disposable, GCHandleType.Weak);
                return _slotCount++;
            }
        }

        private static bool TryGetDisposable(int slot, out IDisposable? disposable)
        {
            lock (_slotsLock)
            {
                bool exists = slot < _slotCount;
                disposable = exists ? (IDisposable?)_slots[slot].Target : null;
                return exists;
            }
        }

        public static void UnregisterGodotObject(GodotObject godotObject, WeakReference<GodotObject> weakReferenceToSelf)
        {
            if (!GodotObjectInstances.TryRemove(weakReferenceToSelf, out _))
                throw new ArgumentException("Godot Object not registered.", nameof(weakReferenceToSelf));
        }

        public static void UnregisterDisposable(ref int slot)
        {
            int registered = Interlocked.Exchange(ref slot, 0);
            if (registered == 0)
                return;

            lock (_slotsLock)
            {
                _slots[registered].Target = null;
                _freeSlots.Push(registered);
            }
        }
    }
}
