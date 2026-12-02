namespace SenTwin.ScriptCore;

public readonly record struct Vector2(float X, float Y)
{
    public static Vector2 Zero => default;
    public static Vector2 One => new(1.0f, 1.0f);
    public float LengthSquared => X * X + Y * Y;
    public float Length => MathF.Sqrt(LengthSquared);

    public static Vector2 operator +(Vector2 left, Vector2 right) =>
        new(left.X + right.X, left.Y + right.Y);
    public static Vector2 operator -(Vector2 left, Vector2 right) =>
        new(left.X - right.X, left.Y - right.Y);
    public static Vector2 operator *(Vector2 value, float scale) =>
        new(value.X * scale, value.Y * scale);
    public static Vector2 operator /(Vector2 value, float scale) =>
        scale == 0.0f
            ? throw new DivideByZeroException()
            : new(value.X / scale, value.Y / scale);
}

public readonly record struct Vector3(float X, float Y, float Z)
{
    public static Vector3 Zero => default;
    public static Vector3 One => new(1.0f, 1.0f, 1.0f);
    public static Vector3 Up => new(0.0f, 1.0f, 0.0f);
    public static Vector3 Right => new(1.0f, 0.0f, 0.0f);
    public static Vector3 Forward => new(0.0f, 0.0f, 1.0f);
    public float LengthSquared => X * X + Y * Y + Z * Z;
    public float Length => MathF.Sqrt(LengthSquared);

    public static Vector3 operator +(Vector3 left, Vector3 right) =>
        new(left.X + right.X, left.Y + right.Y, left.Z + right.Z);
    public static Vector3 operator -(Vector3 left, Vector3 right) =>
        new(left.X - right.X, left.Y - right.Y, left.Z - right.Z);
    public static Vector3 operator *(Vector3 value, float scale) =>
        new(value.X * scale, value.Y * scale, value.Z * scale);
    public static Vector3 operator /(Vector3 value, float scale) =>
        scale == 0.0f
            ? throw new DivideByZeroException()
            : new(value.X / scale, value.Y / scale, value.Z / scale);
}

public readonly record struct Quaternion(float X, float Y, float Z, float W)
{
    public static Quaternion Identity => new(0.0f, 0.0f, 0.0f, 1.0f);
}

public readonly record struct Color(float R, float G, float B, float A = 1.0f)
{
    public static Color Clear => new(0.0f, 0.0f, 0.0f, 0.0f);
    public static Color Black => new(0.0f, 0.0f, 0.0f);
    public static Color White => new(1.0f, 1.0f, 1.0f);
    public static Color Red => new(1.0f, 0.0f, 0.0f);
    public static Color Green => new(0.0f, 1.0f, 0.0f);
    public static Color Blue => new(0.0f, 0.0f, 1.0f);
}
