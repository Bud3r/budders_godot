using System;
using System.Collections.Generic;
using System.Threading;
using Godot.NativeInterop;

#nullable enable

namespace Godot
{
    internal interface IFinalizedNativeValue
    {
        void Release();
    }

    /// <summary>
    /// Frees the native values of finalized <see cref="StringName"/>, <see cref="Collections.Array"/>, etc. a while
    /// after their finalizers run.
    /// Native calls take a copy of the native value, which doesn't root the object it comes from. If that was the
    /// object's last use, the GC can finalize it while the call is still using the value, so freeing it right away
    /// would leave the call with a dangling pointer.
    /// </summary>
    internal static class FinalizedNativeValues
    {
        // Values are freed after one to two of these. Only has to outlast the native calls in progress.
        private const long GraceMsec = 1000;

        private static readonly object _pendingLock = new();
        private static readonly object _releaseLock = new();
        private static List<IFinalizedNativeValue> _recent = new();
        private static List<IFinalizedNativeValue> _old = new();
        private static List<IFinalizedNativeValue>? _spare;
        private static long _lastSwapMsec;
        private static bool _shutDown;

        internal static void ReleaseLater(IFinalizedNativeValue value)
        {
            lock (_pendingLock)
            {
                if (!_shutDown)
                {
                    _recent.Add(value);
                    return;
                }
            }

            value.Release();
        }

        internal static void OnFrame()
        {
            long now = System.Environment.TickCount64;
            if (now - _lastSwapMsec < GraceMsec)
                return;

            _lastSwapMsec = now;

            List<IFinalizedNativeValue> toRelease;
            lock (_pendingLock)
            {
                toRelease = _old;
                _old = _recent;
                _recent = Interlocked.Exchange(ref _spare, null) ?? new List<IFinalizedNativeValue>(_old.Count);
            }

            // Freeing a value can free resources with it, so it's kept off the main thread, as finalizers do.
            if (toRelease.Count > 0)
                ThreadPool.UnsafeQueueUserWorkItem(static values => ReleaseAndKeepList(values), toRelease, preferLocal: false);
        }

        /// <summary>
        /// Frees everything pending. From here on, values are freed as soon as they're finalized.
        /// </summary>
        internal static void ReleaseAll()
        {
            List<IFinalizedNativeValue> old, recent;
            lock (_pendingLock)
            {
                _shutDown = true;
                (old, recent) = (_old, _recent);
                (_old, _recent) = (new(), new());
            }

            Release(old);
            Release(recent);
        }

        private static void ReleaseAndKeepList(List<IFinalizedNativeValue> values)
        {
            Release(values);
            values.Clear();
            Volatile.Write(ref _spare, values);
        }

        private static void Release(List<IFinalizedNativeValue> values)
        {
            lock (_releaseLock)
            {
                foreach (var value in values)
                {
                    try
                    {
                        value.Release();
                    }
                    catch (Exception e)
                    {
                        ExceptionUtils.LogException(e);
                    }
                }
            }
        }
    }
}
