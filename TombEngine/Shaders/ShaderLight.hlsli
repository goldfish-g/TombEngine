#ifndef SHADER_LIGHT
#define SHADER_LIGHT

#include "./CBCamera.hlsli"
#include "./Math.hlsli"

#define COLOR_MODULATION_SCALE 2.0f

float3 ModulateColor(float3 color)
{
    return (color * COLOR_MODULATION_SCALE);
}

// What one point or spot light can add to a color, before ModulateColor: before 2.0, half of what it can since.
float LightLimit()
{
    return (MadeFor < MADE_FOR_2_0) ? 1.0f / COLOR_MODULATION_SCALE : 1.0f;
}

// Up to 1.5, no point or spot light was stronger than 1, and up to 1.9.2, no light's shine.
float LightIntensity(float intensity)
{
    return (MadeFor < MADE_FOR_1_7) ? saturate(intensity) : intensity;
}

float ShineIntensity(float intensity)
{
    return (MadeFor < MADE_FOR_1_10) ? saturate(intensity) : intensity;
}

// How much of a spot light gets to a point: what its cone leaves, from the cosines of its inner and outer angle, and
// what the distance leaves. Its light has this formula since 1.7, its shine since 1.10.
float2 SpotAttenuation(float cosine, float2 cone, float dist, float2 range, int since)
{
    if (MadeFor < since)
    {
        float2 angles = max(cosine - cone, 0.0f) / max(1.0f - cone, EPSILON);

        // In 1.1.0 alone, the distance took nothing.
        float falloff = (MadeFor == MADE_FOR_1_1) ? 1.0f : saturate((range.y - dist) / (range.y - range.x + 1.0f));

        return float2(saturate(angles.x * 2.0f + angles.y), falloff);
    }

    float angleAttenuation = saturate((cosine - cone.y) / (cone.x - cone.y));
    float distanceAttenuation = saturate((range.y - dist) / (range.y - range.x));
    return float2(angleAttenuation, distanceAttenuation);
}

float3 GammaCorrection(float3 color)
{
	return saturate(pow(color, 1.0f / Gamma));
}

static float RoughnessToExpMul(float roughness)
{
    float r = saturate(roughness);
    r = max(r, 0.04);
    float gloss = 1.0 - r;
    return lerp(0.04, 4.0, gloss * gloss);
}

float3 DoSpecularPoint(float3 pos, float3 n, ShaderLight light, float strength, float specularIntensity, float roughness)
{
    float m = saturate(sign(strength));

    float3 lightPos = light.Position.xyz;
    float radius = light.Out;

    float dist = distance(lightPos, pos);
    float attenuation = saturate((radius - dist) / max(radius, EPSILON));

    float3 lightDir = normalize(lightPos - pos);
    float3 reflectDir = reflect(lightDir, n);

    float3 color = light.Color.xyz;
    float intenSpec = lerp(saturate(specularIntensity), 1.0, m) * ShineIntensity(light.Intensity);
			
    float expBase = RoughnessToExpMul(roughness);
    float expMul = lerp(expBase, 1.0, m);
	
    float strengthUsed = lerp(1.0, strength, m);
    float expVal = max((strengthUsed * SPEC_FACTOR) * expMul, 1.0);
	
    float vr = saturate(dot(CamDirectionWS.xyz, reflectDir));
    float spec = pow(vr, max(expVal, 1.0));

    return attenuation * spec * color * intenSpec;
}

float3 DoSpecularSun(float3 n, ShaderLight light, float strength, float specularIntensity, float roughness)
{
    float m = saturate(sign(strength));

    float3 lightDir = -normalize(light.Direction);
    float3 reflectDir = reflect(lightDir, n);

    float3 color = light.Color.xyz;
    float intenSpec = lerp(saturate(specularIntensity), 1.0, m) * ShineIntensity(light.Intensity);

    float expBase = RoughnessToExpMul(roughness);
    float expMul = lerp(expBase, 1.0, m);
	
    float strengthUsed = lerp(1.0, strength, m);
    float expVal = max((strengthUsed * SPEC_FACTOR) * expMul, 1.0);
	
    float vr = saturate(dot(CamDirectionWS.xyz, reflectDir));
    float spec = pow(vr, max(expVal, 1.0));

    return spec * color * intenSpec;
}

float3 DoSpecularSpot(float3 pos, float3 n, ShaderLight light, float strength, float specularIntensity, float roughness)
{
    float m = saturate(sign(strength));

    float3 lightPos = light.Position.xyz;
    float radius = light.Out;

    float dist = distance(lightPos, pos);
    float attenuation = saturate((radius - dist) / max(radius, EPSILON));

    float3 lightDir = normalize(lightPos - pos);
    float3 reflectDir = reflect(lightDir, n);

    float3 color = light.Color.xyz;
    float intenSpec = lerp(saturate(specularIntensity), 1.0, m) * ShineIntensity(light.Intensity);
			
    float expBase = RoughnessToExpMul(roughness);
    float expMul = lerp(expBase, 1.0, m);
	
    float strengthUsed = lerp(1.0, strength, m);
    float expVal = max((strengthUsed * SPEC_FACTOR) * expMul, 1.0);
	
    float vr = saturate(dot(CamDirectionWS.xyz, reflectDir));
    float spec = pow(vr, max(expVal, 1.0));
	
    float cosine = dot(-lightDir, light.Direction.xyz);
    float2 cone = float2(light.InRange, light.OutRange);
    float2 range = float2(light.In, light.Out);
    float2 reach = SpotAttenuation(cosine, cone, dist, range, MADE_FOR_1_10);

    return reach.x * reach.y * spec * color * intenSpec;
}

float3 DoPointLight(float3 pos, float3 normal, ShaderLight light, bool ignoreColor = false)
{
    float3 lightVec = light.Position.xyz - pos;
    float  distance = length(lightVec);
    float3 lightDir = normalize(lightVec);

    float attenuation = saturate((light.Out - distance) / (light.Out - light.In));
    float d = saturate(dot(normal, lightDir));

    if (!ignoreColor)
		return clamp(light.Color.xyz * LightIntensity(light.Intensity) * attenuation * d, 0.0f, LightLimit());
		
	return saturate(light.Intensity * attenuation * d);
}

float3 DoShadowLight(float3 pos, float3 normal, ShaderLight light)
{
    float3 lightVec = light.Position.xyz - pos;
    float distance = length(lightVec);
    float3 lightDir = normalize(lightVec);

    float attenuation = saturate((light.Out - distance) / (light.Out - light.In));
    float d = saturate(dot(normal, lightDir));

    float absolute = light.Color.xyz * light.Intensity * attenuation;
    float directional = absolute * d;

    return saturate((absolute * 0.33f) + (directional * 0.66f)) * 2.0f;
}

float3 DoSpotLight(float3 pos, float3 normal, ShaderLight light, bool ignoreColor = false)
{
    float3 lightVec = pos - light.Position.xyz;
    float  distance = length(lightVec);
    float3 lightDir = normalize(lightVec);

    float cosine = dot(lightDir, light.Direction.xyz);
    float2 cone = float2(light.InRange, light.OutRange);
    float2 range = float2(light.In, light.Out);
    float2 attenuation = SpotAttenuation(cosine, cone, distance, range, MADE_FOR_1_7);

    float d = saturate(dot(normal, -lightDir));

    if (!ignoreColor)
		return clamp(light.Color.xyz * LightIntensity(light.Intensity) * attenuation.x * attenuation.y * d, 0.0f, LightLimit());
		
	return saturate(light.Intensity * attenuation.x * attenuation.y * d);
}

// Up to 1.5, a light in motion lit a room without limit, less and less from its middle to its end.
float3 DoRoomLight1_5(float3 pos, float3 normal, ShaderLight light)
{
    float3 lightVec = light.Position.xyz - pos;
    float attenuation = saturate((light.Out - length(lightVec)) / light.Out);
    return light.Color.xyz * (attenuation * attenuation * saturate(dot(normal, normalize(lightVec))));
}

void DoPointAndSpotLight(float3 pos, float3 normal, ShaderLight light, float specularIntensity, float roughness, out float3 pointOutput, out float3 spotOutput)
{
    float3 lightVec = light.Position.xyz - pos;
    float  distance = length(lightVec);
    float3 lightDir = normalize(lightVec);

    float cosine = dot(-lightDir, light.Direction.xyz);
    float distanceAttenuation = saturate((light.Out - distance) / (light.Out - light.In));
    float angleAttenuation = saturate((cosine - light.OutRange) / (light.InRange - light.OutRange));

    float d = saturate(dot(normal, lightDir));
    pointOutput = clamp(light.Color.xyz * light.Intensity * distanceAttenuation * d, 0.0f, LightLimit());
    spotOutput  = clamp(light.Color.xyz * light.Intensity * angleAttenuation * distanceAttenuation * d, 0.0f, LightLimit());

    pointOutput += DoSpecularSpot(pos, normal, light, 0.0f, specularIntensity, roughness);
    spotOutput += DoSpecularSpot(pos, normal, light, 0.0f, specularIntensity, roughness);
}

float3 DoDirectionalLight(float3 pos, float3 normal, ShaderLight light)
{
    // In 1.0, the light of a sun went toward the zero point of the level.
    float3 lightDir = (MadeFor < MADE_FOR_1_1) ? normalize(pos + light.Direction.xyz) : -light.Direction.xyz;
    float d = saturate(dot(lightDir, normal));
    return light.Color.xyz * light.Intensity * d;
}

float DoFogBulb(float3 pos, ShaderFogBulb bulb)
{
	// We find the intersection points p0 and p1 between the sphere of the fog bulb and the ray from camera to vertex.
	// The magnitude of (p2 - p1) is used as the fog factor.
	// We need to consider different cases for getting the correct points.
	// We use the geometric solution as in legacy engines. An analytic solution also exists.

	float3 p0;
	float3 p1;

	p0 = p1 = float3(0, 0, 0);

	float3 bulbToVertex = pos - bulb.Position;
	float bulbToVertexSquaredDistance = pow(pos.x - bulb.Position.x, 2) + pow(pos.y - bulb.Position.y, 2) + pow(pos.z - bulb.Position.z, 2);
	float3 cameraToVertexDirection = normalize(pos - CamPositionWS);
	float cameraToVertexSquaredDistance = pow(pos.x - CamPositionWS.x, 2) + pow(pos.y - CamPositionWS.y, 2) + pow(pos.z - CamPositionWS.z, 2);
		
	if (bulb.SquaredCameraToFogBulbDistance < bulb.SquaredRadius)
	{
		// Camera is INSIDE the bulb

		if (bulbToVertexSquaredDistance < bulb.SquaredRadius)
		{
			// Vertex is INSIDE the bulb

			p0 = CamPositionWS;
			p1 = pos;
		}
		else
		{
			// Vertex is OUTSIDE the bulb

			float Tca = dot(bulb.FogBulbToCameraVector, cameraToVertexDirection);
			float d2 = bulb.SquaredCameraToFogBulbDistance - Tca * Tca;
			float Thc = sqrt(bulb.SquaredRadius - d2);
			float t1 = Tca + Thc;

			p0 = CamPositionWS;
			p1 = CamPositionWS + cameraToVertexDirection * t1;
		}
	}
	else
	{
		// Camera is OUTSIDE the bulb

		if (bulbToVertexSquaredDistance < bulb.SquaredRadius)
		{
			// Vertex is INSIDE the bulb

			float Tca = dot(bulb.FogBulbToCameraVector, cameraToVertexDirection);
			float d2 = bulb.SquaredCameraToFogBulbDistance - Tca * Tca;
			float Thc = sqrt(bulb.SquaredRadius - d2);
			float t0 = Tca - Thc;

			p0 = CamPositionWS + cameraToVertexDirection * t0;
			p1 = pos;
		}
		else
		{
			// Vertex is OUTSIDE the bulb

			float Tca = dot(bulb.FogBulbToCameraVector, cameraToVertexDirection);

			if (Tca > 0 && cameraToVertexSquaredDistance > Tca * Tca)
			{
				float d2 = bulb.SquaredCameraToFogBulbDistance - Tca * Tca;
				if (d2 < bulb.SquaredRadius)
				{
					float Thc = sqrt(bulb.SquaredRadius - d2);

					float t0 = Tca - Thc;
					float t1 = Tca + Thc;

					p0 = CamPositionWS + cameraToVertexDirection * t0;
					p1 = CamPositionWS + cameraToVertexDirection * t1;
				}
				else
				{
					return 0;
				}
			}
			else
			{
				return 0;
			}
		}
	}

	float fog = length(p1 - p0) * bulb.Density / 255.0f;

	return fog;
}

float DoFogBulbForSky(float3 pos, ShaderFogBulb bulb)
{
	// We find the intersection points p0 and p1 between the sphere of the fog bulb and the ray from camera to vertex.
	// The magnitude of (p2 - p1) is used as the fog factor.
	// We need to consider different cases for getting the correct points.
	// We use the geometric solution as in legacy engines. An analytic solution also exists.

	float3 p0;
	float3 p1;

	p0 = p1 = float3(0, 0, 0);

	float3 cameraToVertexDirection = normalize(pos - CamPositionWS);
	
	if (bulb.SquaredCameraToFogBulbDistance < bulb.SquaredRadius)
	{
		// Camera is INSIDE the bulb

		// Vertex is ALWAYS OUTSIDE the bulb

		float Tca = dot(bulb.FogBulbToCameraVector, cameraToVertexDirection);
		float d2 = bulb.SquaredCameraToFogBulbDistance - Tca * Tca;
		float Thc = sqrt(bulb.SquaredRadius - d2);
		float t1 = Tca + Thc;

		p0 = CamPositionWS;
		p1 = CamPositionWS + cameraToVertexDirection * t1;
	}
	else
	{
		// Camera is OUTSIDE the bulb

		// Vertex is ALWAYS OUTSIDE the bulb

		float Tca = dot(bulb.FogBulbToCameraVector, cameraToVertexDirection);

		if (Tca > 0)
		{
			float d2 = bulb.SquaredCameraToFogBulbDistance - Tca * Tca;
			if (d2 < bulb.SquaredRadius)
			{
				float Thc = sqrt(bulb.SquaredRadius - d2);

				float t0 = Tca - Thc;
				float t1 = Tca + Thc;

				p0 = CamPositionWS + cameraToVertexDirection * t0;
				p1 = CamPositionWS + cameraToVertexDirection * t1;
			}
			else
			{
				return 0;
			}
		}
		else
		{
			return 0;
		}
	}

	float fog = length(p1 - p0) * bulb.Density / 255.0f;

	return fog;
}

float DoDistanceFogForVertex(float3 pos)
{
	float fog = 0.0f;

	if (FogMaxDistance > 0.0f)
	{
		float d = length(CamPositionWS.xyz - pos);
		fog = clamp((d - FogMinDistance * 1024) / (FogMaxDistance * 1024 - FogMinDistance * 1024), 0, 1);
	}

	return fog;
}

float4 DoFogBulbsForVertex(float3 pos)
{
	float4 fog = float4(0.0f, 0.0f, 0.0f, 0.0f);

	for (int i = 0; i < NumFogBulbs; i++)
	{
		float fogFactor = DoFogBulb(pos, FogBulbs[i]);
		float3 fogColor = ModulateColor(FogBulbs[i].Color.xyz) * fogFactor;

		fog.xyz += fogColor;
		fog.w += fogFactor;

		fog.w = saturate(fog.w);
	}

	return fog;
}

float4 DoFogBulbsForSky(float3 pos)
{
	float4 fog = float4(0.0f, 0.0f, 0.0f, 0.0f);

	for (int i = 0; i < NumFogBulbs; i++)
	{
		float fogFactor = DoFogBulbForSky(pos, FogBulbs[i]);
		float3 fogColor = ModulateColor(FogBulbs[i].Color.xyz) * fogFactor;

		fog.xyz += fogColor;
		fog.w += fogFactor;

		fog.w = saturate(fog.w);
	}

	return fog;
}

// What the lights of an object add up to.
struct LightSum
{
	float3 Diffuse;
	float3 Shadow;
	float3 Specular;
};

void AddLight(inout LightSum sum, ShaderLight light, int lightTypeMask, float3 pos, float3 normal, float sheen, float specular, float roughness)
{
	if (lightTypeMask & LT_MASK_SUN)
	{
		float isSun = step(0.5f, float(light.Type == LT_SUN));
		sum.Diffuse += isSun * ModulateColor(DoDirectionalLight(pos, normal, light));
		sum.Specular += isSun * ModulateColor(DoSpecularSun(normal, light, sheen, specular, roughness));
	}

	if (lightTypeMask & LT_MASK_POINT)
	{
		float isPoint = step(0.5f, float(light.Type == LT_POINT));
		sum.Diffuse += isPoint * ModulateColor(DoPointLight(pos, normal, light));
		sum.Specular += isPoint * ModulateColor(DoSpecularPoint(pos, normal, light, sheen, specular, roughness));
	}

	if (lightTypeMask & LT_MASK_SPOT)
	{
		float isSpot = step(0.5f, float(light.Type == LT_SPOT));
		sum.Diffuse += isSpot * ModulateColor(DoSpotLight(pos, normal, light));
		sum.Specular += isSpot * ModulateColor(DoSpecularSpot(pos, normal, light, sheen, specular, roughness));
	}

	if (lightTypeMask & LT_MASK_SHADOW)
	{
		float isShadow = step(0.5f, float(light.Type == LT_SHADOW));
		sum.Shadow += isShadow * ModulateColor(DoShadowLight(pos, normal, light));
	}
}

float3 CombineLights(LightSum sum, float3 ambient, float3 vertex, float3 tex, float fogBulbsDensity, float3 emissive)
{
	float3 shadow = saturate(sum.Shadow);
	float3 diffuse = sum.Diffuse * tex;

	// Up to 1.9.1, the light of the room gave no more than 1, and a shadow took no more than that light.
	float3 roomLight = ambient - shadow;
	if (MadeFor < MADE_FOR_1_9_2)
		roomLight = saturate(roomLight);

	float3 ambTex = roomLight * tex;
	float3 combined = ambTex + diffuse + sum.Specular + emissive;

	combined -= float3(fogBulbsDensity, fogBulbsDensity, fogBulbsDensity);
	
	return saturate(combined * vertex);
}

float3 StaticLight(float3 vertex, float3 tex, float fogBulbsDensity, float3 emissive)
{
    float3 result = tex * vertex + emissive;

	result -= float3(fogBulbsDensity, fogBulbsDensity, fogBulbsDensity);

	return saturate(result);
}

#endif