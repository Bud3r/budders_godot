using System;
using System.Collections.Concurrent;
using System.Collections.Generic;
using System.Diagnostics;
using System.Diagnostics.CodeAnalysis;
using System.Linq;
using System.Runtime.CompilerServices;
using System.Threading;

namespace Godot.Bridge;

#nullable enable

public static partial class ScriptManagerBridge
{
    private static void AddUnique<TKey, TValue>(ConcurrentDictionary<TKey, TValue> map, TKey key, TValue value)
        where TKey : notnull
    {
        if (!map.TryAdd(key, value))
            throw new ArgumentException($"An item with the same key has already been added. Key: {key}");
    }

    [SuppressMessage("Design", "CA1001", MessageId = "Types that own disposable fields should be disposable",
            Justification = "Not applicable. The class functions as a persistent singleton.")]
    private class ScriptTypeBiMap
    {
        public readonly ReaderWriterLockSlim ReadWriteLock = new(LockRecursionPolicy.SupportsRecursion);

        // Concurrent, as single lookups don't take the lock.
        private readonly ConcurrentDictionary<IntPtr, Type> _scriptTypeMap = new();
        private readonly ConcurrentDictionary<Type, IntPtr> _typeScriptMap = new();

        public void Add(IntPtr scriptPtr, Type scriptType)
        {
            // TODO: What if this is called while unloading a load context, but after we already did cleanup in preparation for unloading?

            Debug.Assert(!scriptType.IsGenericTypeDefinition, $"A generic type definition must never be added to the script type map. Type: {scriptType}.");

            AddUnique(_scriptTypeMap, scriptPtr, scriptType);
            AddUnique(_typeScriptMap, scriptType, scriptPtr);

            if (AlcReloadCfg.IsAlcReloadingEnabled)
            {
                AddTypeForAlcReloading(scriptType);
            }
        }

        public void Remove(IntPtr scriptPtr)
        {
            if (_scriptTypeMap.TryRemove(scriptPtr, out Type? scriptType))
                _ = _typeScriptMap.TryRemove(scriptType, out _);
        }

        public bool RemoveByScriptType(Type scriptType, out IntPtr scriptPtr)
        {
            if (_typeScriptMap.TryRemove(scriptType, out scriptPtr))
                return _scriptTypeMap.TryRemove(scriptPtr, out _);
            return false;
        }

        [MethodImpl(MethodImplOptions.AggressiveInlining)]
        public Type GetScriptType(IntPtr scriptPtr) => _scriptTypeMap[scriptPtr];

        [MethodImpl(MethodImplOptions.AggressiveInlining)]
        public bool TryGetScriptType(IntPtr scriptPtr, [MaybeNullWhen(false)] out Type scriptType) =>
            _scriptTypeMap.TryGetValue(scriptPtr, out scriptType);

        [MethodImpl(MethodImplOptions.AggressiveInlining)]
        public bool TryGetScriptPtr(Type scriptType, out IntPtr scriptPtr) =>
            _typeScriptMap.TryGetValue(scriptType, out scriptPtr);

        [MethodImpl(MethodImplOptions.AggressiveInlining)]
        public bool IsScriptRegistered(IntPtr scriptPtr) => _scriptTypeMap.ContainsKey(scriptPtr);
    }

    private class PathScriptTypeBiMap
    {
        private readonly ConcurrentDictionary<string, Type> _pathTypeMap = new();
        private readonly ConcurrentDictionary<Type, string> _typePathMap = new();

        public System.Collections.Generic.ICollection<string> Paths => _pathTypeMap.Keys;

        public void Add(string scriptPath, Type scriptType)
        {
            AddUnique(_pathTypeMap, scriptPath, scriptType);

            // Due to partial classes, more than one file can point to the same type, so
            // there could be duplicate keys in this case. We only add a type as key once.
            _typePathMap.TryAdd(scriptType, scriptPath);
        }

        public void RemoveByScriptType(Type scriptType)
        {
            foreach (var pair in _pathTypeMap
                         .Where(p => p.Value == scriptType).ToArray())
            {
                _pathTypeMap.TryRemove(pair.Key, out _);
            }

            _typePathMap.TryRemove(scriptType, out _);
        }

        [MethodImpl(MethodImplOptions.AggressiveInlining)]
        public bool TryGetScriptType(string scriptPath, [MaybeNullWhen(false)] out Type scriptType) =>
            // This must never return true for a generic type definition, we only consider script types
            // the types that can be attached to a Node/Resource (non-generic or constructed generic types).
            _pathTypeMap.TryGetValue(scriptPath, out scriptType) && !scriptType.IsGenericTypeDefinition;

        [MethodImpl(MethodImplOptions.AggressiveInlining)]
        public bool TryGetScriptPath(Type scriptType, [MaybeNullWhen(false)] out string scriptPath)
        {
            if (scriptType.IsGenericTypeDefinition)
            {
                // This must never return true for a generic type definition, we only consider script types
                // the types that can be attached to a Node/Resource (non-generic or constructed generic types).
                scriptPath = null;
                return false;
            }

            return _typePathMap.TryGetValue(scriptType, out scriptPath);
        }

        [MethodImpl(MethodImplOptions.AggressiveInlining)]
        public bool TryGetGenericTypeDefinitionPath(Type genericTypeDefinition, [MaybeNullWhen(false)] out string scriptPath)
        {
            Debug.Assert(genericTypeDefinition.IsGenericTypeDefinition);
            return _typePathMap.TryGetValue(genericTypeDefinition, out scriptPath);
        }
    }
}
