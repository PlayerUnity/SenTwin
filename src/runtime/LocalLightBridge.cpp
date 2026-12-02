#include "LocalLightBridge.h"
#include "RuntimeBehavior.h"
#include <cstring>
#include <algorithm>
#include <cmath>

namespace sentwin::runtime {
NativeManagedBridgeResult execute_local_light_query(RuntimeBehaviorContext& context,
    const SenTwinLocalLightRequest& query, SenTwinLocalLightResponse& output) {
    const auto fail=[](std::int32_t code,const char* text) {return NativeManagedBridgeResult{code,text};};
    const auto& token=query.Token;
    if (!context.valid() || query.Reserved || token.Reserved || token.Kind>1 || query.Operation>SenTwinLocalLight_ShadowResolution)
        return fail(SenTwinManagedBridgeStatus_InvalidArgument,"Invalid local light request");
    const auto length=std::find(std::begin(token.ObjectId),std::end(token.ObjectId),0)-std::begin(token.ObjectId);
    if (!length || length==128) return fail(SenTwinManagedBridgeStatus_InvalidArgument,"Local light stable ID is invalid");
    const auto type=token.Kind?ComponentType::SpotLight:ComponentType::PointLight;
    const RuntimeLocalLightIdentity identity{GameObjectId(std::string(reinterpret_cast<const char*>(token.ObjectId),length)),type,
        token.SceneScope,token.PlaySession,token.RuntimeEpoch,token.ComponentIdentity};
    if (query.Operation!=SenTwinLocalLight_Bind && (!identity.component || !identity.scene_scope ||
        identity.play!=context.play_session_generation.value() || identity.epoch!=context.runtime_epoch.value()))
        return fail(SenTwinManagedBridgeStatus_InvalidHandle,"Local light reference belongs to an expired scope");
    if (query.Operation==SenTwinLocalLight_Bind && (identity.component || identity.scene_scope || identity.play || identity.epoch))
        return fail(SenTwinManagedBridgeStatus_InvalidArgument,"Local light binding must not contain an old token");
    auto state=context.runtime_mutation->read_local_light(identity);
    if (!state || state->identity.play!=context.play_session_generation.value() || state->identity.epoch!=context.runtime_epoch.value())
        return fail(SenTwinManagedBridgeStatus_InvalidHandle,"Local light component or scope is unavailable");
    if (query.Operation>SenTwinLocalLight_Read && query.Operation!=SenTwinLocalLight_ShadowRead) {
        using Id=scene::ComponentPropertyId;
        Id property{}; scene::ComponentPropertyValue value;
        switch(query.Operation) {
        case SenTwinLocalLight_Color: property=token.Kind?Id::SpotLightColor:Id::PointLightColor; value=glm::vec3(query.X,query.Y,query.Z); break;
        case SenTwinLocalLight_Intensity: property=token.Kind?Id::SpotLightIntensity:Id::PointLightIntensity; value=query.X; break;
        case SenTwinLocalLight_Range: property=token.Kind?Id::SpotLightRange:Id::PointLightRange; value=query.X; break;
        case SenTwinLocalLight_CastShadows:
            if(query.X!=0 && query.X!=1)return fail(SenTwinManagedBridgeStatus_InvalidArgument,"Cast Shadows requires 0 or 1");
            property=token.Kind?Id::SpotLightCastShadows:Id::PointLightCastShadows;value=query.X==1;break;
        case SenTwinLocalLight_ShadowStrength:property=token.Kind?Id::SpotLightShadowStrength:Id::PointLightShadowStrength;value=query.X;break;
        case SenTwinLocalLight_ShadowBias:property=token.Kind?Id::SpotLightShadowBias:Id::PointLightShadowBias;value=query.X;break;
        case SenTwinLocalLight_ShadowNormalBias:property=token.Kind?Id::SpotLightShadowNormalBias:Id::PointLightShadowNormalBias;value=query.X;break;
        case SenTwinLocalLight_ShadowResolution:
            if(query.X!=256 && query.X!=512 && query.X!=1024)return fail(SenTwinManagedBridgeStatus_InvalidArgument,"Unsupported local shadow resolution");
            property=token.Kind?Id::SpotLightShadowResolution:Id::PointLightShadowResolution;value=static_cast<std::uint32_t>(query.X);break;
        default:
            if (!token.Kind) return fail(SenTwinManagedBridgeStatus_InvalidArgument,"Point light has no cone angles");
            property=Id::SpotLightAngles;
            value=glm::vec2(query.Operation==SenTwinLocalLight_Outer?state->data.inner_spot_angle:query.X,
                query.Operation==SenTwinLocalLight_Inner?state->data.outer_spot_angle:
                query.Operation==SenTwinLocalLight_Angles?query.Y:query.X);
            break;
        }
        const auto before=state->data;
        if (!preview_local_light_property(*state,property,value))
            return fail(SenTwinManagedBridgeStatus_InvalidArgument,"Local light value violates component constraints");
        if (state->data!=before) {
            RuntimeMutationRequest request;
            request.kind=RuntimeMutationRequest::Kind::SetValue; request.target_id=state->identity.object;
            request.component_type=type; request.property_id=static_cast<std::uint32_t>(property);
            request.scene_scope=state->identity.scene_scope; request.component_identity=state->identity.component;
            request.value=value;
            const auto result=context.submit_runtime_mutation(std::move(request));
            if (!result.success()) return {SenTwinManagedBridgeStatus_NativeCallbackFailed,result.diagnostic};
        }
    }
    output.Token=token;
    output.Token.SceneScope=state->identity.scene_scope; output.Token.PlaySession=state->identity.play;
    output.Token.RuntimeEpoch=state->identity.epoch; output.Token.ComponentIdentity=state->identity.component;
    output.R=state->data.color.r; output.G=state->data.color.g; output.B=state->data.color.b;
    output.Intensity=state->data.intensity; output.Range=state->data.range;
    output.Inner=state->data.inner_spot_angle; output.Outer=state->data.outer_spot_angle;
    if(query.Operation==SenTwinLocalLight_ShadowRead) {
        const auto& s=state->data.shadow;output.R=s.cast_shadows?1.f:0.f;output.G=s.strength;output.B=s.depth_bias;
        output.Intensity=s.normal_bias;output.Range=float(s.resolution);
    }
    return {};
}
}
