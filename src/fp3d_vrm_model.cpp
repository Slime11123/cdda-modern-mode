#include "fp3d_player_model.h"

#include <mutex>
#include <unordered_map>
#include <stdexcept>
#include <utility>

namespace fp3d_player_model
{
namespace
{
struct model_registry {
    std::mutex mutex;
    std::unordered_map<std::string, std::weak_ptr<const model>> resources;
};

model_registry &shared_models()
{
    static model_registry registry;
    return registry;
}
}

std::shared_ptr<const model> find_model_resource( const std::string &content_hash )
{
    auto &registry = shared_models();
    const std::lock_guard<std::mutex> lock( registry.mutex );
    const auto found = registry.resources.find( content_hash );
    return found == registry.resources.end() ? nullptr : found->second.lock();
}

std::shared_ptr<const model> share_model_resource( model resource )
{
    if( resource.content_hash.empty() ) {
        return std::make_shared<const model>( std::move( resource ) );
    }
    auto &registry = shared_models();
    const std::lock_guard<std::mutex> lock( registry.mutex );
    for( auto it = registry.resources.begin(); it != registry.resources.end(); ) {
        if( it->second.expired() ) {
            it = registry.resources.erase( it );
        } else {
            ++it;
        }
    }
    const auto found = registry.resources.find( resource.content_hash );
    if( found != registry.resources.end() ) {
        if( auto existing = found->second.lock() ) {
            return existing;
        }
    }
    auto shared = std::make_shared<const model>( std::move( resource ) );
    registry.resources.insert_or_assign( shared->content_hash, shared );
    return shared;
}

instance::instance( std::shared_ptr<const model> resource ) : resource_( std::move( resource ) )
{
    if( !resource_ ) {
        throw std::invalid_argument( "A player model instance requires a model resource" );
    }
    pose_.resize( resource_->nodes.size() );
    reset_pose();
}

const std::shared_ptr<const model> &instance::resource() const
{
    return resource_;
}

const std::vector<node_transform> &instance::pose() const
{
    return pose_;
}

node_transform &instance::local_transform( const std::size_t node )
{
    return pose_.at( node );
}

void instance::reset_pose()
{
    for( std::size_t node = 0; node < pose_.size(); ++node ) {
        pose_[node] = resource_->nodes[node].rest_transform;
    }
}

model_manager::selection_id model_manager::begin_selection()
{
    pending_ = ++next_selection_;
    load_error_.clear();
    return *pending_;
}

bool model_manager::finish_selection( const selection_id selection, load_result result )
{
    if( pending_ != selection ) {
        return false;
    }
    if( auto *error = std::get_if<std::string>( &result ) ) {
        pending_.reset();
        load_error_ = std::move( *error );
        return true;
    }

    return finish_selection( selection, share_model_resource( std::move( std::get<model>( result ) ) ) );
}

bool model_manager::finish_selection( const selection_id selection, std::shared_ptr<const model> resource )
{
    if( pending_ != selection || !resource ) {
        return false;
    }
    if( !active_ || active_->resource() != resource ) {
        active_.emplace( std::move( resource ) );
    }
    pending_.reset();
    return true;
}

void model_manager::use_tiles()
{
    pending_.reset();
    active_.reset();
    load_error_.clear();
}

instance *model_manager::active()
{
    return active_ ? &*active_ : nullptr;
}

const instance *model_manager::active() const
{
    return active_ ? &*active_ : nullptr;
}

const std::string &model_manager::load_error() const
{
    return load_error_;
}

} // namespace fp3d_player_model
