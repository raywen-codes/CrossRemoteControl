const Joi = require('joi');

const schemas = {
    login: Joi.object({
        username: Joi.string().required().min(1).max(64),
        password: Joi.string().required().min(6).max(128)
    }),
    refresh: Joi.object({
        refresh_token: Joi.string().required()
    }),
    createUser: Joi.object({
        username: Joi.string().required().min(1).max(64),
        password: Joi.string().required().min(6).max(128),
        role: Joi.string().valid('admin', 'operator', 'user').required()
    }),
    changePassword: Joi.object({
        old_password: Joi.string().required(),
        new_password: Joi.string().required().min(6).max(128)
    })
};

function validate(schemaName) {
    return (req, res, next) => {
        const schema = schemas[schemaName];
        if (!schema) return next();
        const { error } = schema.validate(req.body, { abortEarly: false });
        if (error) {
            return res.status(400).json({
                error: { code: 'VALIDATION_ERROR', message: error.details.map(d => d.message).join('; ') }
            });
        }
        next();
    };
}

module.exports = { validate, schemas };
