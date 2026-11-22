#include "../../../include/druid.h"

Mat4 getViewProjection(const Camera* camera)
{
    Vec3 forward = quatTransform(camera->orientation, v3Forward);
    Vec3 up = quatTransform(camera->orientation, v3Up);
    Vec3 target = v3Add(camera->pos, forward);

    Mat4 view = mat4LookAt(camera->pos, target, up);

    return mat4Mul(camera->projection, view);
}

PhysRay cameraScreenPointToRay(const Camera *camera, Vec2 screenPos, f32 screenWidth, f32 screenHeight)
{
    // Pixel -> NDC. Y is flipped: screen space is top-left origin/Y-down,
    // NDC is bottom-left origin/Y-up.
    f32 ndcX = (2.0f * screenPos.x / screenWidth)  - 1.0f;
    f32 ndcY = 1.0f - (2.0f * screenPos.y / screenHeight);

    Mat4 invViewProj = mat4Inverse(getViewProjection(camera));

    Vec4 nearWorld = mat4TransformVec4(invViewProj, (Vec4){ ndcX, ndcY, -1.0f, 1.0f });
    Vec4 farWorld  = mat4TransformVec4(invViewProj, (Vec4){ ndcX, ndcY,  1.0f, 1.0f });

    Vec3 nearPos = v3Scale((Vec3){ nearWorld.x, nearWorld.y, nearWorld.z }, 1.0f / nearWorld.w);
    Vec3 farPos  = v3Scale((Vec3){ farWorld.x,  farWorld.y,  farWorld.z  }, 1.0f / farWorld.w);

    PhysRay ray;
    ray.origin      = nearPos;
    ray.direction    = v3Norm(v3Sub(farPos, nearPos));
    ray.maxDistance  = camera->farClip - camera->nearClip;
    return ray;
}
Mat4 getView(const Camera* camera, b8 removeTranslation) 
{
    // Get the forward and up vectors
    Vec3 forward = quatTransform(camera->orientation, v3Forward);
    Vec3 up = quatTransform(camera->orientation, v3Up);
    // Get the target position
    Vec3 target = v3Add(camera->pos, forward);
    // Calculate the view matrix
    Mat4 view = mat4LookAt(camera->pos, target, up);
    if (removeTranslation) 
    {
        Mat3 rotationPart = mat4ToMat3(view);
        view = mat3ToMat4(rotationPart);
    }
    
    return view;
}

void initCamera(Camera* camera, const Vec3 pos, f32 fov, f32 aspect, f32 nearClip, f32 farClip)
{
    camera->pos         = pos;
    camera->orientation = quatIdentity();
    camera->fovDeg      = fov;
    camera->aspect      = aspect;
    camera->nearClip    = nearClip;
    camera->farClip     = farClip;
    camera->projection  = mat4Perspective(fov, aspect, nearClip, farClip);
}

void moveForward(Camera* camera, f32 amt)
{
    	// Get the forward vector
		Vec3 forward = quatTransform(camera->orientation, v3Forward);			
        // Move the camera forward
	    camera->pos = v3Add(camera->pos, v3Scale(forward, amt));
}


void moveRight(Camera* camera, f32 amt)
{
	//get the right vector
	Vec3 right = quatTransform(camera->orientation, v3Right);
	//move the camera right
    camera->pos = v3Add(camera->pos, v3Scale(right, amt));
}


void pitch(Camera* camera, f32 angle) 
{
    //get the right vector
	Vec3 right = quatTransform(camera->orientation, v3Right);

    //create pitch quaternion based on the right vector
    Vec4 pitchQuat = quatFromAxisAngle(right, radians(angle));
	

    //apply the pitch quaternion to the camera's orientation
    camera->orientation = quatNormalize(quatMul(camera->orientation, pitchQuat));

}

void rotateY(Camera* camera, f32 angle) {
    //create yaw quaternion based on the world-up vector
    Vec4 yawQuat = quatFromAxisAngle(v3Up, radians(angle));


    //apply the yaw quaternion to the camera's orientation
    camera->orientation = quatNormalize(quatMul(camera->orientation, yawQuat));



}

void cameraSetPerspective(Camera *cam, f32 fovDeg, f32 aspect, f32 nearClip, f32 farClip)
{
    if (!cam) return;
    cam->fovDeg   = fovDeg;
    cam->aspect   = aspect;
    cam->nearClip = nearClip;
    cam->farClip  = farClip;
    cam->projection = mat4Perspective(radians(fovDeg), aspect, nearClip, farClip);
}

void cameraSetFov(Camera *cam, f32 fovDeg)
{
    if (!cam) return;
    cam->fovDeg     = fovDeg;
    cam->projection = mat4Perspective(radians(fovDeg), cam->aspect, cam->nearClip, cam->farClip);
}

void cameraSetOrthographic(Camera *cam, f32 left, f32 right, f32 bottom, f32 top, f32 nearClip, f32 farClip)
{
    if (!cam) return;
    cam->projection = mat4Ortho(left, right, bottom, top, nearClip, farClip);
}
