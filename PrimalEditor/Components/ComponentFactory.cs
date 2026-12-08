// Copyright (c) Arash Khatami
// Distributed under the MIT license. See the LICENSE file in the project root for more information.
using PrimalEditor.Content;
using System;

namespace PrimalEditor.Components;

enum ComponentType
{
    Transform = 0,
    Geometry = 2,
}

static class ComponentFactory
{
    public static Func<GameEntity, object, Component> GetCreationFunction(ComponentType componentType)
    {
        return componentType switch
        {
            ComponentType.Transform => (entity, _) => new Transform(entity),
            ComponentType.Geometry => (entity, data) => new Geometry(entity, (AssetInfo)data),
            _ => throw new ArgumentOutOfRangeException(nameof(componentType)),
        };
    }

    public static ComponentType ToEnumType(this Component component)
    {
        return component switch
        {
            Transform _ => ComponentType.Transform,
            Geometry _ => ComponentType.Geometry,
            _ => throw new ArgumentException("Unknown component type"),
        };
    }
}
